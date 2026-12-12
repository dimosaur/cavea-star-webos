// SPDX-License-Identifier: GPL-3.0-only
// Feeds elementary-stream packets to the TV's media pipeline (Starfish, libplayerAPIs), the way
// Kodi's xbmc/cores/VideoPlayer/MediaPipelineWebOS.cpp does: Widevine frames arrive already wrapped
// for the secure video path by the CDM, and the picture lands on the video plane under our window.
#pragma once

#include "isa_host.h"

#include <atomic>
#include <cstdint>
#include <memory>
#include <string>

class StarfishMediaAPIs;

class StarfishPlayer
{
public:
  StarfishPlayer();
  ~StarfishPlayer();

  bool Load(const IsaStream& video, const IsaStream* audio, const std::string& windowId,
            const std::string& appId);
  // false: the pipeline is full or far enough ahead; offer the same packet again later.
  bool Feed(const DEMUX_PACKET& packet, bool isVideo);
  void VideoChanged(); // a new representation of the same codec
  void Flush();        // before a seek: the next video packet starts a new segment
  bool Pause();
  bool Play();
  void EndOfStream();
  void Unload();

  bool Loaded() const { return m_loaded; }
  bool Ended() const { return m_ended; }
  bool Failed() const { return m_failed; }
  double PositionSeconds() const { return static_cast<double>(m_pts.load()) / 1e9; }

private:
  static void OnEvent(int type, int64_t numValue, const char* strValue, void* data);

  std::unique_ptr<StarfishMediaAPIs> m_api;
  std::atomic<bool> m_loaded{false};
  std::atomic<bool> m_started{false};
  std::atomic<bool> m_needSegment{true};
  std::atomic<bool> m_ended{false};
  std::atomic<bool> m_failed{false};
  std::atomic<int64_t> m_pts{0};
  int64_t m_fedVideoPts = -1;
  int64_t m_fedAudioPts = -1;
};
