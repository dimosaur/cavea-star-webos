// SPDX-License-Identifier: GPL-3.0-only
// Hosts Kodi's inputstream.adaptive add-on (DASH/HLS, Widevine through the TV's CDM) outside Kodi,
// through the add-on C ABI Kodi itself uses (xbmc/addons/binary-addons, InputStreamAddon.cpp).
#pragma once

#include <kodi/c-api/addon-instance/inputstream.h>

#include <atomic>
#include <map>
#include <string>
#include <vector>

struct IsaStream
{
  int id = 0;
  INPUTSTREAM_TYPE type = INPUTSTREAM_TYPE_NONE;
  std::string codec;
  int profile = 0;
  unsigned width = 0, height = 0, fpsRate = 0, fpsScale = 0;
  unsigned channels = 0, sampleRate = 0;
  std::vector<uint8_t> extraData;
  bool encrypted = false;
  STREAM_CRYPTO_KEY_SYSTEM keySystem = STREAM_CRYPTO_KEY_SYSTEM_NONE;
  std::string language;
};

// set: the add-on's downloads give up (leaving a stream must not wait out a stalled one)
void IsaSetAbortFlag(const std::atomic<bool>* flag);
// The film's video qualities, in lines, highest first: how many (0 unknown).
int IsaVideoLines(int* out, int max);

class IsaHost
{
public:
  ~IsaHost();

  // addonDir holds inputstream.adaptive.so and its resources; userDir is writable (CDM storage).
  bool Load(const std::string& addonDir, const std::string& userDir);
  // props: list-item properties, e.g. "inputstream.adaptive.drm_legacy".
  bool Open(const std::string& url,
            const std::string& mimeType,
            const std::map<std::string, std::string>& props,
            const std::string& audioLang = "",
            int maxHeight = 0); // the picture's lines, the nearest at most, kept; 0: as the connection carries
  // The add-on opens an encrypted stream even when its decryption failed, and then calls it clear: Refused
  // tells. CdmNotReady: because the TV's CDM did not start, which another try can cure.
  bool Refused() const;
  bool CdmNotReady() const;
  // The first video and one audio stream (audioLang's, else Georgian, else the first), enabled and opened.
  const std::vector<IsaStream>& Streams() const { return m_streams; }
  // Every audio and subtitle stream there is, opened or not.
  const std::vector<IsaStream>& Audios() const { return m_audios; }
  const std::vector<IsaStream>& Subtitles() const { return m_subtitles; }
  // In place of the one open; a SeekTime must follow. False: the old one goes on.
  bool SwitchAudio(int id);
  // The whole file then comes from Read as one packet with this id, or never: the add-on does not tell a failed
  // download from a file it had before. CloseSubtitle after it.
  void OpenSubtitle(int id);
  void CloseSubtitle(int id);
  DEMUX_PACKET* Read();
  static void Free(DEMUX_PACKET* packet);
  int TotalTimeMs();
  // How far the film is downloaded, in seconds; 0 unknown. ForgetLoaded: before going back.
  double LoadedTo() const;
  void ForgetLoaded();
  // From the key frame near it. False: the streams may be gone, and Read would only say the end.
  bool SeekTime(double seconds);
  // At a stream-change packet: the add-on gives nothing more of a stream whose quality changed until it is opened
  // again. RefreshStreams once the packets before it are fed.
  void ReopenStreams();
  void RefreshStreams();
  void Close();

private:
  void* m_lib = nullptr;
  KODI_ADDON_HDL m_addonBase = nullptr;
  std::vector<IsaStream> m_streams, m_audios, m_subtitles;
  bool m_opened = false;
};
