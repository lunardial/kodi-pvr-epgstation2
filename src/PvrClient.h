/*
 *  Copyright (C) 2026 lunardial
 *
 *  SPDX-License-Identifier: GPL-3.0-only
 *  See LICENSE for more information.
 */

#pragma once

#include "EpgStationClient.h"
#include "PositionStore.h"
#include "LiveDemux.h"
#include "LiveProxy.h"
#include "RecordedStream.h"
#include "Settings.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include <kodi/addon-instance/PVR.h>

class ATTR_DLL_LOCAL CPvrClient : public kodi::addon::CInstancePVRClient
{
public:
  explicit CPvrClient(const kodi::addon::IInstanceInfo& instance);
  ~CPvrClient() override;

  // Connects to EPGStation and loads the channel list. Never throws.
  void Connect();

  // General
  PVR_ERROR GetCapabilities(kodi::addon::PVRCapabilities& capabilities) override;
  PVR_ERROR GetBackendName(std::string& name) override;
  PVR_ERROR GetBackendVersion(std::string& version) override;
  PVR_ERROR GetBackendHostname(std::string& hostname) override;
  PVR_ERROR GetConnectionString(std::string& connection) override;
  PVR_ERROR GetDriveSpace(uint64_t& total, uint64_t& used) override;

  // Channels
  PVR_ERROR GetChannelsAmount(int& amount) override;
  PVR_ERROR GetChannels(bool radio, kodi::addon::PVRChannelsResultSet& results) override;
  PVR_ERROR GetChannelGroupsAmount(int& amount) override;
  PVR_ERROR GetChannelGroups(bool radio, kodi::addon::PVRChannelGroupsResultSet& results) override;
  PVR_ERROR GetChannelGroupMembers(const kodi::addon::PVRChannelGroup& group,
                                   kodi::addon::PVRChannelGroupMembersResultSet& results) override;
  PVR_ERROR GetChannelStreamProperties(
      const kodi::addon::PVRChannel& channel,
      PVR_SOURCE source,
      std::vector<kodi::addon::PVRStreamProperty>& properties) override;

  // EPG
  PVR_ERROR GetEPGForChannel(int channelUid,
                             time_t start,
                             time_t end,
                             kodi::addon::PVREPGTagsResultSet& results) override;

  // Recordings
  PVR_ERROR GetRecordingsAmount(bool deleted, int& amount) override;
  PVR_ERROR GetRecordings(bool deleted, kodi::addon::PVRRecordingsResultSet& results) override;
  PVR_ERROR DeleteRecording(const kodi::addon::PVRRecording& recording) override;
  PVR_ERROR GetRecordingSize(const kodi::addon::PVRRecording& recording, int64_t& size) override;
  PVR_ERROR SetRecordingLastPlayedPosition(const kodi::addon::PVRRecording& recording,
                                           int lastplayedposition) override;
  PVR_ERROR GetRecordingLastPlayedPosition(const kodi::addon::PVRRecording& recording,
                                           int& position) override;
  PVR_ERROR GetRecordingStreamProperties(
      const kodi::addon::PVRRecording& recording,
      std::vector<kodi::addon::PVRStreamProperty>& properties) override;

  // Timers (reservations and rules)
  PVR_ERROR GetTimerTypes(std::vector<kodi::addon::PVRTimerType>& types) override;
  PVR_ERROR GetTimersAmount(int& amount) override;
  PVR_ERROR GetTimers(kodi::addon::PVRTimersResultSet& results) override;
  PVR_ERROR AddTimer(const kodi::addon::PVRTimer& timer) override;
  PVR_ERROR DeleteTimer(const kodi::addon::PVRTimer& timer, bool forceDelete) override;
  PVR_ERROR UpdateTimer(const kodi::addon::PVRTimer& timer) override;
  PVR_ERROR IsEPGTagRecordable(const kodi::addon::PVREPGTag& tag, bool& isRecordable) override;

  // Chasing playback of recordings that are still being written
  bool OpenRecordedStream(const kodi::addon::PVRRecording& recording, int64_t& streamId) override;
  void CloseRecordedStream(int64_t streamId) override;
  int ReadRecordedStream(int64_t streamId, unsigned char* buffer, unsigned int size) override;
  int64_t SeekRecordedStream(int64_t streamId, int64_t position, int whence) override;
  int64_t LengthRecordedStream(int64_t streamId) override;
  PVR_ERROR IsRecordedStreamRealTime(int64_t streamId, bool& isRealTime) override;
  PVR_ERROR GetRecordedStreamTimes(int64_t streamId, kodi::addon::PVRStreamTimes& times) override;
  // Kodi calls this instead of GetRecordedStreamTimes() unless multiple recorded
  // streams are supported.
  PVR_ERROR GetStreamTimes(kodi::addon::PVRStreamTimes& times) override;

  // Live TV demultiplexed by the add-on (Mirakurun, see LiveDemux)
  bool OpenLiveStream(const kodi::addon::PVRChannel& channel) override;
  void CloseLiveStream() override;
  PVR_ERROR GetStreamProperties(std::vector<kodi::addon::PVRStreamProperties>& properties) override;
  DEMUX_PACKET* DemuxRead() override;
  void DemuxAbort() override;
  void DemuxFlush() override;
  void DemuxReset() override;
  bool IsRealTimeStream() override { return true; }
  bool CanPauseStream() override { return false; }
  bool CanSeekStream() override { return false; }

private:
  static std::optional<std::string> HttpRequest(const std::string& method,
                                                const std::string& url,
                                                const std::string& jsonBody);
  const epgstation2::Recording* FindRecording(const std::string& recordingId) const;
  std::string ChannelName(int64_t channelId) const;
  void StartUpdateThread();
  // Size samples of recordings in progress, used to estimate how many seconds have
  // actually been recorded (a recording may start after the program began).
  void RecordSize(int64_t recordedId, int64_t size);
  int64_t EstimateRecordedSeconds(int64_t recordedId, time_t start, time_t end) const;
  int LiveEdgePosition(const epgstation2::Recording& recording) const;
  void UpdateLoop();
  bool UseMirakurun() const;
  bool UseLiveDemux() const;
  // EPGStation creates rule reservations in the background, so poll the timers a few
  // more times shortly after a change.
  void ScheduleTimerFollowUp();
  static unsigned int ToUniqueId(int64_t channelId);
  static int ChannelNumber(const epgstation2::Channel& channel);
  static bool IsRadio(const epgstation2::Channel& channel);
  static bool IsSubChannel(const epgstation2::Channel& channel);
  std::string GroupName(const std::string& channelType) const;
  bool LoadChannels();

  epgstation2::Settings m_settings;
  epgstation2::EpgStationClient m_api;

  // Recursive: Kodi calls back into the add-on on the same thread while results are
  // transferred (e.g. during PVRTimersResultSet::Add), so the lock may be re-entered.
  std::recursive_mutex m_mutex;
  bool m_connected = false;
  std::string m_backendVersion;
  std::vector<epgstation2::Channel> m_channels;
  std::map<unsigned int, int64_t> m_uidToChannelId;
  std::vector<epgstation2::Recording> m_recordings;
  std::vector<epgstation2::Reserve> m_reserves;
  std::vector<epgstation2::Rule> m_rules;
  int64_t ChannelIdFromUid(int uid);
  epgstation2::RecordedStream m_recordedStream;
  std::atomic<int64_t> m_recordedStreamId{0};
  std::atomic<time_t> m_recordedStreamStart{0};
  std::atomic<time_t> m_recordedStreamEnd{0};

  epgstation2::PositionStore m_positions;

  struct SizeGrowth
  {
    time_t firstTime = 0;
    int64_t firstSize = 0;
    time_t lastTime = 0;
    int64_t lastSize = 0;
  };
  mutable std::mutex m_growthMutex;
  std::map<int64_t, SizeGrowth> m_growth;

  epgstation2::LiveProxy m_liveProxy;
  epgstation2::LiveDemux m_liveDemux{*this};

  std::thread m_updateThread;
  std::mutex m_updateMutex;
  std::condition_variable m_updateCondition;
  std::atomic<bool> m_stopUpdate{false};
  bool m_updateWake = false; // guarded by m_updateMutex
  int m_timerFollowUps = 0; // guarded by m_updateMutex
  std::chrono::steady_clock::time_point m_timerFollowUpAt; // guarded by m_updateMutex
};
