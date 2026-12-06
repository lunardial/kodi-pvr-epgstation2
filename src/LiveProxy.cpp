/*
 *  Copyright (C) 2026 lunardial
 *
 *  SPDX-License-Identifier: GPL-3.0-only
 *  See LICENSE for more information.
 */

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#endif

#include "LiveProxy.h"

#include "LiveStream.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <vector>

#include <kodi/General.h>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
using SocketLength = int;
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>
using SocketLength = socklen_t;
#endif

namespace epgstation2
{

namespace
{

#ifdef _WIN32
using Socket = SOCKET;
const Socket kInvalid = INVALID_SOCKET;
void CloseSocket(Socket s)
{
  closesocket(s);
}
bool InitSockets()
{
  static const bool ok = [] {
    WSADATA data;
    return WSAStartup(MAKEWORD(2, 2), &data) == 0;
  }();
  return ok;
}
constexpr int kSendFlags = 0;
#else
using Socket = int;
const Socket kInvalid = -1;
void CloseSocket(Socket s)
{
  close(s);
}
bool InitSockets()
{
  return true;
}
#ifdef MSG_NOSIGNAL
constexpr int kSendFlags = MSG_NOSIGNAL;
#else
constexpr int kSendFlags = 0;
#endif
#endif

Socket ToSocket(intptr_t s)
{
  return static_cast<Socket>(s);
}

bool SendAll(Socket s, const uint8_t* data, size_t size)
{
  while (size > 0)
  {
    const int chunk = static_cast<int>((std::min<size_t>)(size, 1 << 20));
    const int sent = send(s, reinterpret_cast<const char*>(data), chunk, kSendFlags);
    if (sent <= 0)
      return false;
    data += sent;
    size -= static_cast<size_t>(sent);
  }
  return true;
}

// Waits up to `ms` for the socket to become readable.
bool WaitReadable(Socket s, int ms)
{
  fd_set set;
  FD_ZERO(&set);
  FD_SET(s, &set);
  timeval tv{ms / 1000, (ms % 1000) * 1000};
  return select(static_cast<int>(s) + 1, &set, nullptr, nullptr, &tv) > 0;
}

// Reads the request head; returns the method and path, or empty strings.
void ReadRequest(Socket s, std::string& method, std::string& path)
{
  std::string head;
  char buffer[1024];
  while (head.find("\r\n\r\n") == std::string::npos && head.size() < 16384)
  {
    if (!WaitReadable(s, 5000))
      return;
    const int n = recv(s, buffer, sizeof(buffer), 0);
    if (n <= 0)
      return;
    head.append(buffer, static_cast<size_t>(n));
  }
  const size_t sp1 = head.find(' ');
  const size_t sp2 = sp1 == std::string::npos ? sp1 : head.find(' ', sp1 + 1);
  if (sp2 == std::string::npos)
    return;
  method = head.substr(0, sp1);
  path = head.substr(sp1 + 1, sp2 - sp1 - 1);
}

} // namespace

LiveProxy::~LiveProxy()
{
  Stop();
}

bool LiveProxy::Start(UrlResolver resolver, double prebufferSeconds)
{
  Stop();
  if (!InitSockets())
    return false;

  const Socket listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
  if (listener == kInvalid)
    return false;

  sockaddr_in address{};
  address.sin_family = AF_INET;
  address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  address.sin_port = 0; // any free port
  SocketLength length = sizeof(address);
  if (bind(listener, reinterpret_cast<sockaddr*>(&address), sizeof(address)) != 0 ||
      listen(listener, 4) != 0 ||
      getsockname(listener, reinterpret_cast<sockaddr*>(&address), &length) != 0)
  {
    CloseSocket(listener);
    kodi::Log(ADDON_LOG_ERROR, "Live proxy: cannot listen on 127.0.0.1");
    return false;
  }

  m_resolver = std::move(resolver);
  m_prebufferSeconds = prebufferSeconds;
  m_listen = static_cast<intptr_t>(listener);
  m_port = ntohs(address.sin_port);
  m_stop = false;
  m_acceptThread = std::thread([this] { AcceptLoop(); });
  kodi::Log(ADDON_LOG_INFO, "Live proxy listening on 127.0.0.1:%d", m_port);
  return true;
}

void LiveProxy::Stop()
{
  if (m_listen == -1)
    return;
  m_stop = true;
  ++m_generation; // ends the stream being served
  if (m_acceptThread.joinable())
    m_acceptThread.join();
  CloseSocket(ToSocket(m_listen));
  m_listen = -1;
  m_port = 0;

  // Serving threads are detached; wait for them to notice the stop.
  for (int i = 0; i < 100; ++i)
  {
    {
      std::lock_guard<std::mutex> lock(m_threadsMutex);
      if (m_activeThreads == 0)
        break;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
  }
}

std::string LiveProxy::Url(int64_t channelId) const
{
  if (m_port == 0)
    return {};
  return "http://127.0.0.1:" + std::to_string(m_port) + "/live/" + std::to_string(channelId);
}

void LiveProxy::AcceptLoop()
{
  const Socket listener = ToSocket(m_listen);
  while (!m_stop)
  {
    if (!WaitReadable(listener, 200))
      continue;
    const Socket client = accept(listener, nullptr, nullptr);
    if (client == kInvalid)
      continue;

    {
      std::lock_guard<std::mutex> lock(m_threadsMutex);
      ++m_activeThreads;
    }
    std::thread([this, client] {
      Serve(static_cast<intptr_t>(client));
      std::lock_guard<std::mutex> lock(m_threadsMutex);
      --m_activeThreads;
    }).detach();
  }
}

void LiveProxy::Serve(intptr_t clientHandle)
{
  const Socket client = ToSocket(clientHandle);
  const int noDelay = 1;
  setsockopt(client, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&noDelay),
             sizeof(noDelay));

  std::string method;
  std::string path;
  ReadRequest(client, method, path);

  const std::string prefix = "/live/";
  int64_t channelId = 0;
  if (path.compare(0, prefix.size(), prefix) == 0)
    channelId = std::strtoll(path.c_str() + prefix.size(), nullptr, 10);

  if (channelId <= 0 || (method != "GET" && method != "HEAD"))
  {
    static const char kNotFound[] =
        "HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
    SendAll(client, reinterpret_cast<const uint8_t*>(kNotFound), sizeof(kNotFound) - 1);
    CloseSocket(client);
    return;
  }

  static const char kHeader[] = "HTTP/1.1 200 OK\r\n"
                                "Content-Type: video/mp2t\r\n"
                                "Cache-Control: no-cache\r\n"
                                "Connection: close\r\n\r\n";
  if (method == "HEAD")
  {
    SendAll(client, reinterpret_cast<const uint8_t*>(kHeader), sizeof(kHeader) - 1);
    CloseSocket(client);
    return;
  }

  const uint64_t generation = ++m_generation; // a new stream replaces the current one
  LiveStream upstream;
  if (!upstream.Open(m_resolver(channelId), m_prebufferSeconds) || generation != m_generation)
  {
    static const char kUnavailable[] =
        "HTTP/1.1 503 Service Unavailable\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
    SendAll(client, reinterpret_cast<const uint8_t*>(kUnavailable), sizeof(kUnavailable) - 1);
    upstream.Close();
    CloseSocket(client);
    return;
  }

  // The pre-buffer goes out with the header in one burst; the rest follows as it arrives.
  bool ok = SendAll(client, reinterpret_cast<const uint8_t*>(kHeader), sizeof(kHeader) - 1);
  std::vector<uint8_t> buffer(256 * 1024);
  while (ok && !m_stop && generation == m_generation)
  {
    const int read = upstream.Read(buffer.data(), static_cast<unsigned int>(buffer.size()));
    if (read <= 0)
      break;
    ok = SendAll(client, buffer.data(), static_cast<size_t>(read));
  }

  upstream.Close();
  CloseSocket(client);
}

} // namespace epgstation2
