/*
 *  Copyright (C) 2026 lunardial
 *
 *  SPDX-License-Identifier: GPL-3.0-only
 *  See LICENSE for more information.
 */

#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <thread>

#include <kodi/AddonBase.h>

namespace epgstation2
{

// Small HTTP server on 127.0.0.1 that relays a Mirakurun service stream to Kodi.
//
// Kodi starts a live stream quickly and smoothly when the first response already holds
// a little more than a second of data (that is how EPGStation's stream behaves), but
// Mirakurun sends a channel only at broadcast speed. The proxy reads the start of the
// stream first (from a video sequence header, see LiveStream) and then sends it to Kodi
// in one go, followed by the rest of the stream as it arrives.
//
// Only one stream is relayed at a time: a new request ends the previous one.
class ATTR_DLL_LOCAL LiveProxy
{
public:
  // Maps a request path ("/live/<channelId>") to the upstream URL.
  using UrlResolver = std::function<std::string(int64_t channelId)>;

  ~LiveProxy();

  bool Start(UrlResolver resolver, double prebufferSeconds);
  void Stop();
  // URL that Kodi should play for the channel; empty if the proxy is not running.
  std::string Url(int64_t channelId) const;

private:
  void AcceptLoop();
  void Serve(intptr_t client);

  UrlResolver m_resolver;
  double m_prebufferSeconds = 1.0;
  intptr_t m_listen = -1;
  int m_port = 0;
  std::thread m_acceptThread;
  std::atomic<bool> m_stop{false};
  // Incremented for every stream request; a serving thread stops when it is no longer current.
  std::atomic<uint64_t> m_generation{0};
  std::mutex m_threadsMutex;
  int m_activeThreads = 0;
};

} // namespace epgstation2
