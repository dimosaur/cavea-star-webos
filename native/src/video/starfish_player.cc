// SPDX-License-Identifier: GPL-3.0-only
// Load payload, feed protocol and pacing follow Kodi's MediaPipelineWebOS.cpp (GPL-2.0-or-later).
#include "starfish_player.h"

#include <player-factory/custompipeline.hpp>
#include <player-factory/customplayer.hpp>
#include <starfish-media-pipeline/StarfishMediaAPIs.h>

#include <dlfcn.h>

#include <cinttypes>
#include <cstdio>
#include <sstream>

namespace
{
constexpr int64_t MAX_FEED_AHEAD_NS = 1'600'000'000; // Kodi: MAX_FEED_AHEAD_TIME
constexpr int SVP_VERSION = 40;                      // webOS 5 and later
constexpr unsigned MAX_SRC_BUFFER_VIDEO = 8 * 1024 * 1024;
constexpr unsigned MAX_SRC_BUFFER_AUDIO = 2 * 1024 * 1024;

void Log(const std::string& msg)
{
  std::fprintf(stderr, "[starfish] %s\n", msg.c_str());
}

// webOS 11+ takes the codec by const reference, older releases (and the SDK header) by value.
bool MaxVideoResolution(const std::string& codec, int32_t& w, int32_t& h, int32_t& fps)
{
  using ByRef = bool (*)(const std::string&, int32_t*, int32_t*, int32_t*);
  using ByValue = bool (*)(std::string, int32_t*, int32_t*, int32_t*);
  if (auto f = reinterpret_cast<ByRef>(dlsym(
          RTLD_DEFAULT, "_ZN3smp4util21getMaxVideoResolutionERKNSt7__cxx1112basic_stringIcSt11"
                        "char_traitsIcESaIcEEEPiS9_S9_")))
    return f(codec, &w, &h, &fps);
  if (auto f = reinterpret_cast<ByValue>(dlsym(
          RTLD_DEFAULT, "_ZN3smp4util21getMaxVideoResolutionENSt7__cxx1112basic_stringIcSt11"
                        "char_traitsIcESaIcEEEPiS7_S7_")))
    return f(codec, &w, &h, &fps);
  return false;
}

std::string StarfishCodec(const std::string& isaCodec)
{
  if (isaCodec == "h264")
    return "H264";
  if (isaCodec == "hevc")
    return "H265";
  if (isaCodec == "vp9")
    return "VP9";
  if (isaCodec == "av1")
    return "AV1";
  if (isaCodec == "aac")
    return "AAC";
  if (isaCodec == "ac3")
    return "AC3";
  if (isaCodec == "eac3")
    return "AC3 PLUS";
  if (isaCodec == "opus")
    return "OPUS";
  return "";
}

int64_t PacketNs(double dvdTime)
{
  return static_cast<int64_t>(dvdTime * 1000.0); // DVD_TIME_BASE is microseconds
}
} // namespace

StarfishPlayer::StarfishPlayer() = default;

StarfishPlayer::~StarfishPlayer()
{
  Unload();
}

bool StarfishPlayer::Load(const IsaStream& video, const IsaStream* audio,
                          const std::string& windowId, const std::string& appId)
{
  const std::string vcodec = StarfishCodec(video.codec);
  if (vcodec.empty() || !video.width || !video.height)
  {
    Log("unsupported video: " + video.codec);
    return false;
  }

  std::ostringstream contents;
  contents << "\"codec\":{\"video\":\"" << vcodec << "\"";
  std::string audioInfo;
  if (audio)
  {
    const std::string acodec = StarfishCodec(audio->codec);
    if (acodec.empty())
    {
      Log("unsupported audio: " + audio->codec);
      return false;
    }
    contents << ",\"audio\":\"" << acodec << "\"";
    if (acodec == "AAC")
    {
      // AudioSpecificConfig: the first 5 bits are the object type (Kodi: profile + 1).
      const int objectType = audio->extraData.empty() ? 2 : (audio->extraData[0] >> 3);
      std::ostringstream a;
      a << ",\"aacInfo\":{\"channels\":" << audio->channels << ",\"profile\":" << objectType
        << ",\"format\":\"" << (audio->extraData.empty() ? "adts" : "raw")
        << "\",\"frequency\":" << audio->sampleRate / 1000.0 << "}";
      audioInfo = a.str();
    }
  }
  contents << "}" << audioInfo;
  contents << ",\"format\":\"RAW\",\"provider\":\"" << appId << "\"";
  contents << ",\"esInfo\":{\"pauseAtDecodeTime\":true,\"seperatedPTS\":true,\"ptsToDecode\":0"
           << ",\"videoWidth\":" << video.width << ",\"videoHeight\":" << video.height;
  if (video.fpsRate && video.fpsScale)
    contents << ",\"videoFpsValue\":" << video.fpsRate << ",\"videoFpsScale\":" << video.fpsScale;
  contents << "}";

  std::ostringstream opt;
  opt << "{\"windowId\":\"" << windowId << "\",\"appId\":\"" << appId << "\"";
  if (video.encrypted)
    opt << ",\"drm\":{\"type\":\"WIDEVINE_MODULAR\"}";
  if (!audio)
    opt << ",\"needAudio\":false";
  int32_t maxW = 0, maxH = 0, maxFps = 0;
  if (MaxVideoResolution(vcodec, maxW, maxH, maxFps))
    opt << ",\"adaptiveStreaming\":{\"adaptiveResolution\":true,\"maxWidth\":" << maxW
        << ",\"maxHeight\":" << maxH << ",\"maxFrameRate\":" << maxFps << "}";
  else
    Log("no max video resolution");
  opt << ",\"transmission\":{\"contentsType\":\"LIVE\",\"trickType\":\"client-side\"}"
      << ",\"seekMode\":\"keep-rate\",\"useDroppedFrameEvent\":true"
      << ",\"externalStreamingInfo\":{\"contents\":{" << contents.str() << "}";
  if (video.encrypted)
    opt << ",\"svpVersion\":" << SVP_VERSION;
  opt << ",\"streamQualityInfo\":true,\"streamQualityInfoNonFlushable\":true"
      << ",\"streamQualityInfoCorruptedFrame\":true"
      << ",\"bufferingCtrInfo\":{\"preBufferByte\":0,\"bufferMinLevel\":0,\"bufferMaxLevel\":0"
      << ",\"qBufferLevelVideo\":0,\"srcBufferLevelVideo\":{\"minimum\":0,\"maximum\":"
      << MAX_SRC_BUFFER_VIDEO << "},\"qBufferLevelAudio\":0,\"srcBufferLevelAudio\":{\"minimum\":0"
      << ",\"maximum\":" << MAX_SRC_BUFFER_AUDIO << "}}}}";

  const std::string payload = "{\"args\":[{\"mediaTransportType\":\"BUFFERSTREAM\",\"option\":" +
                              opt.str() + "}]}";
  Log("load " + payload);

  m_api = std::make_unique<StarfishMediaAPIs>();
  if (!m_api->notifyForeground())
    Log("notifyForeground failed");
  if (!m_api->Load(payload.c_str(), &StarfishPlayer::OnEvent, this))
  {
    Log("Load failed");
    m_api.reset();
    return false;
  }
  return true;
}

void StarfishPlayer::OnEvent(int type, int64_t numValue, const char* strValue, void* data)
{
  auto* self = static_cast<StarfishPlayer*>(data);
  switch (type)
  {
    case PF_EVENT_TYPE_FRAMEREADY:
      self->m_pts = numValue;
      self->m_started = true;
      break;
    case PF_EVENT_TYPE_STR_STATE_UPDATE__LOADCOMPLETED:
      Log("load completed");
      if (!self->m_api->Play())
        Log("Play failed");
      self->m_loaded = true;
      break;
    case PF_EVENT_TYPE_STR_STATE_UPDATE__ENDOFSTREAM:
      Log("end of stream");
      self->m_ended = true;
      break;
    case PF_EVENT_TYPE_INT_ERROR:
      Log("error " + std::to_string(numValue));
      self->m_failed = true;
      break;
    case PF_EVENT_TYPE_STR_ERROR:
      Log(std::string("error ") + (strValue ? strValue : ""));
      self->m_failed = true;
      break;
    case PF_EVENT_TYPE_STR_VIDEO_INFO:
    case PF_EVENT_TYPE_STR_AUDIO_INFO:
    case PF_EVENT_TYPE_STR_RESOURCE_INFO:
      Log("event " + std::to_string(type) + " " + (strValue ? strValue : ""));
      break;
    default:
      break;
  }
}

bool StarfishPlayer::Feed(const DEMUX_PACKET& packet, bool isVideo)
{
  if (!m_api || !m_loaded)
    return false;
  int64_t pts = PacketNs(packet.pts);
  if (isVideo && pts < 0)
    pts = PacketNs(packet.dts);
  if (pts < 0)
    return true; // dropped, as Kodi does
  if (!isVideo && m_needSegment)
    return true; // the segment starts at a video frame; audio before it is dropped

  if (isVideo && m_needSegment)
  {
    const std::string position = "{\"position\":" + std::to_string(pts) + "}";
    if (!m_api->setTimeToDecode(position.c_str()))
      Log("setTimeToDecode failed");
    auto player = static_cast<mediapipeline::CustomPlayer*>(m_api->player.get());
    auto pipeline = static_cast<mediapipeline::CustomPipeline*>(player->getPipeline().get());
    pipeline->sendSegmentEvent();
    m_pts = pts;
    m_needSegment = false;
  }

  const int64_t fed = isVideo ? m_fedVideoPts : m_fedAudioPts;
  if (m_started && fed >= 0 && fed - m_pts.load() > MAX_FEED_AHEAD_NS)
    return false;

  char json[160];
  std::snprintf(json, sizeof json,
                "{\"bufferAddr\":\"%#" PRIxPTR "\",\"bufferSize\":%d,\"pts\":%" PRId64
                ",\"esData\":%d}",
                reinterpret_cast<uintptr_t>(packet.pData), packet.iSize, pts, isVideo ? 1 : 2);
  const std::string result = m_api->Feed(json);
  if (result.find("Ok") != std::string::npos)
  {
    (isVideo ? m_fedVideoPts : m_fedAudioPts) = pts;
    return true;
  }
  if (result.find("BufferFull") != std::string::npos)
    return false;
  Log("feed: " + result);
  return true;
}

void StarfishPlayer::VideoChanged()
{
  m_fedVideoPts = -1;
  m_started = false;
}

void StarfishPlayer::Flush()
{
  if (m_api && !m_api->flush())
    Log("flush failed");
  m_fedVideoPts = m_fedAudioPts = -1;
  m_pts = 0; /* (the old position must not be reported until the new one plays) */
  m_started = false;
  m_needSegment = true;
  m_ended = false;
}

bool StarfishPlayer::Pause()
{
  return m_api && m_api->Pause();
}

bool StarfishPlayer::Play()
{
  return m_api && m_api->Play();
}

void StarfishPlayer::EndOfStream()
{
  if (m_api && !m_api->pushEOS())
    Log("pushEOS failed");
}

void StarfishPlayer::Unload()
{
  if (m_api)
  {
    m_api->Unload();
    m_api.reset();
  }
  m_loaded = false;
}
