// SPDX-License-Identifier: GPL-3.0-only
// webOS playback: one worker thread reads packets from inputstream.adaptive (DASH, Widevine through the
// TV's CDM) and feeds the TV's media pipeline; the UI thread only sets requests and reads the state.
#include "video/video.h"

#include "core/vtt.h"
#include "video/isa_host.h"
#include "video/starfish_player.h"

#include <SDL2/SDL.h>
#include <dlfcn.h>

extern "C" {
#include "cJSON.h"
#include "platform/plat.h"
}

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

namespace
{
std::string g_appId, g_appDir, g_windowId;
std::thread g_worker;
std::atomic<bool> g_stop{false};
std::atomic<int> g_state{VID_IDLE};
std::atomic<double> g_seekTo{-1};
std::atomic<int> g_pauseReq{-1}; // 1 pause, 0 play
std::atomic<double> g_pos{0}, g_dur{0};
std::atomic<double> g_loaded{0};
std::atomic<int> g_height{0};
using Clock = std::chrono::steady_clock;
std::atomic<Clock::time_point> g_wetAt{Clock::time_point{}}; // the last time there was enough to play
// as people name a quality: the lines of a 16:9 frame as wide (1920x800 is 1080p)
int Lines(const IsaStream& v) { return std::max<int>(v.height, (v.width * 9 + 8) / 16); }
std::atomic<bool> g_cdmWait{false}; // the TV's CDM is not up yet, being tried again
// The CDM can refuse to start for a while, then be fine (seen once on webOS 26: 90 s or more, about 10 s a try).
constexpr std::chrono::minutes CDM_PATIENCE{4};
constexpr std::chrono::seconds LOST_EVERY{3}, LOST_MAX{60}; // a lost connection, tried again
constexpr std::chrono::milliseconds DRY_AFTER{700}; // the film plays faster than it downloads
constexpr double DRY_LEFT = 0.3; // s
constexpr double END_MARGIN = 30; // s; the film's own packets can stop a little before its duration
std::atomic<int> g_audioReq{-1};
std::atomic<bool> g_subReq{false}; // g_tracks.sub changed
std::mutex g_trackMu;              // g_tracks, g_subs
constexpr VidTracks NO_TRACKS{0, -1, 0, -1, 0, 0, {}, {}};
VidTracks g_tracks = NO_TRACKS;
std::map<int, Vtt*> g_subs; // by their place in g_tracks, kept once read
std::mutex g_errMu;
std::string g_err;

void Fail(const std::string& e)
{
  std::fprintf(stderr, "[video] %s\n", e.c_str());
  std::lock_guard<std::mutex> l(g_errMu);
  g_err = e;
  g_state = VID_ERROR;
}

struct Source
{
  std::string manifest, license, headers;
  double start = 0;
  std::string audio, subs;
  int maxHeight = 0;
};

std::unique_ptr<IsaHost> OpenStream(const Source& src)
{
  std::map<std::string, std::string> props;
  if (!src.headers.empty())
    props["inputstream.adaptive.common_headers"] = src.headers;
  if (!src.license.empty())
    props["inputstream.adaptive.drm_legacy"] =
        "com.widevine.alpha|" + src.license + "|" + src.headers;
  const auto giveUp = std::chrono::steady_clock::now() + CDM_PATIENCE;
  for (int tries = 1; !g_stop; ++tries)
  {
    auto isa = std::make_unique<IsaHost>();
    const bool open = isa->Load(g_appDir + "/isa", plat_data_dir()) &&
                      isa->Open(src.manifest, "application/dash+xml", props, src.audio,
                                src.maxHeight);
    if (!isa->CdmNotReady())
    {
      g_cdmWait = false;
      if (open && !isa->Refused())
        return isa;
      Fail(isa->Refused() ? "the TV could not unlock the video" : "the stream could not be opened");
      return nullptr;
    }
    std::fprintf(stderr, "[video] the TV's Widevine is not ready, try %d\n", tries);
    if (std::chrono::steady_clock::now() >= giveUp)
    {
      Fail("the TV's copy protection did not start: restart the TV and try again");
      return nullptr;
    }
    g_cdmWait = true;
    isa.reset();
    for (int i = 0; i < 20 && !g_stop; ++i)
      std::this_thread::sleep_for(std::chrono::milliseconds(50));
  }
  return nullptr;
}

int SetTracks(char (*langs)[12], const std::vector<IsaStream>& streams)
{
  int n = 0;
  for (; n < VID_MAX_TRACKS && n < static_cast<int>(streams.size()); ++n)
    std::snprintf(langs[n], sizeof langs[n], "%s", streams[n].language.c_str());
  return n;
}

void ListTracks(const IsaHost& isa, int audioId, const std::string& subs)
{
  std::lock_guard<std::mutex> l(g_trackMu);
  g_tracks.naudio = SetTracks(g_tracks.audioLang, isa.Audios());
  g_tracks.nsubs = SetTracks(g_tracks.subLang, isa.Subtitles());
  g_tracks.audio = g_tracks.sub = -1;
  for (int i = 0; i < g_tracks.naudio; ++i)
    if (isa.Audios()[i].id == audioId)
      g_tracks.audio = i;
  for (int i = g_tracks.nsubs - 1; i >= 0; --i)
    if (!subs.empty() && subs == g_tracks.subLang[i])
      g_tracks.sub = i;
  g_subReq = g_tracks.sub >= 0;
  std::fprintf(stderr, "[video] %d audio, %d subtitles\n", g_tracks.naudio, g_tracks.nsubs);
}

// The file is stamped 0, so it comes ahead of the film's own packets (but for a few, at the very start), which wait
// in `queue` for their turn. A seek or another audio does not wait for it.
constexpr int SUB_AFTER = 50;
Vtt* ReadSubtitle(IsaHost& isa, int id, std::deque<DEMUX_PACKET*>& queue)
{
  isa.OpenSubtitle(id);
  Vtt* cues = nullptr;
  int film = 0;
  for (bool here = false; !here && !g_stop && film < SUB_AFTER && g_seekTo < 0 && g_audioReq < 0;)
  {
    DEMUX_PACKET* p = isa.Read();
    if (!p)
      break;
    here = p->iStreamId == id && p->pData && p->iSize > 0;
    if (here)
      cues = vtt_parse(reinterpret_cast<const char*>(p->pData), static_cast<size_t>(p->iSize));
    if (here || (p->iStreamId != DEMUX_SPECIALID_STREAMCHANGE && p->iSize <= 0))
    {
      IsaHost::Free(p);
      if (!here)
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    else
    {
      if (p->iStreamId == DEMUX_SPECIALID_STREAMCHANGE)
        isa.ReopenStreams();
      queue.push_back(p);
      ++film;
    }
  }
  isa.CloseSubtitle(id);
  return cues;
}

void LoadSubtitle(IsaHost& isa, std::deque<DEMUX_PACKET*>& queue)
{
  int want;
  {
    std::lock_guard<std::mutex> l(g_trackMu);
    want = g_tracks.sub;
    if (want < 0 || g_subs.count(want))
      return;
  }
  Vtt* cues = ReadSubtitle(isa, isa.Subtitles()[want].id, queue);
  if (!cues && (g_seekTo >= 0 || g_audioReq >= 0))
  {
    g_subReq = true; // again after it
    return;
  }
  std::fprintf(stderr, "[video] subtitles %d: %d cues\n", want, cues ? cues->n : 0);
  std::lock_guard<std::mutex> l(g_trackMu);
  if (cues)
    g_subs[want] = cues;
  else if (g_tracks.sub == want)
  {
    g_tracks.sub = -1;
    ++g_tracks.subFailed;
  }
}

bool SameAudio(const IsaStream& a, const IsaStream& b)
{
  return a.codec == b.codec && a.channels == b.channels && a.sampleRate == b.sampleRate &&
         a.extraData == b.extraData;
}

void Run(Source src)
{
  const std::unique_ptr<IsaHost> host = OpenStream(src);
  if (!host)
    return;
  IsaHost& isa = *host;
  const IsaStream* video = nullptr;
  const IsaStream* audio = nullptr;
  for (const IsaStream& s : isa.Streams())
    (s.type == INPUTSTREAM_TYPE_VIDEO ? video : audio) = &s;
  if (!video)
  {
    Fail("no video in the stream");
    return;
  }
  g_height = Lines(*video);
  ListTracks(isa, audio ? audio->id : -1, src.subs);
  g_dur = isa.TotalTimeMs() / 1000.0;
  if (g_dur > 0 && src.start > g_dur - 1)
    src.start = g_dur - 1;
  if (src.start > 0)
  {
    if (!isa.SeekTime(src.start))
    {
      Fail("the stream could not be started at the saved place");
      return;
    }
    g_pos = src.start;
  }

  auto player = std::make_unique<StarfishPlayer>();
  if (!player->Load(*video, audio, g_windowId, g_appId))
  {
    Fail("the TV's player refused the stream");
    return;
  }

  DEMUX_PACKET* pending = nullptr;
  std::deque<DEMUX_PACKET*> queue;
  const auto drop = [&] {
    IsaHost::Free(pending);
    pending = nullptr;
    for (DEMUX_PACKET* p : queue)
      IsaHost::Free(p);
    queue.clear();
  };
  bool paused = false, eos = false, pauseAgain = false;
  double stillAt = -1; // with nothing left to feed: the position, and since when it stands there
  auto stillSince = Clock::now();
  // The packets stopped before the end (the connection): what is buffered plays, then the place is asked for again.
  bool lost = false;
  double fedTo = src.start, lostAt = -2;
  Clock::time_point lostSince, retryAt;
  const auto lose = [&] {
    if (fedTo > lostAt + 1) // not the same place again
    {
      lostAt = fedTo;
      lostSince = Clock::now();
    }
    lost = true;
    retryAt = Clock::now() + LOST_EVERY;
    std::fprintf(stderr, "[video] the stream stopped at %.0f of %.0f s\n", fedTo, g_dur.load());
  };
  while (!g_stop)
  {
    if (player->Failed())
    {
      Fail("the TV's player stopped with an error");
      break;
    }
    if (!lost && g_seekTo < 0 && g_audioReq < 0 && g_subReq.exchange(false))
      LoadSubtitle(isa, queue);
    g_loaded = isa.LoadedTo();
    const double at = player->PositionSeconds();
    if (!eos || paused || at != stillAt)
    {
      stillAt = at;
      stillSince = Clock::now();
    }
    const bool still = eos && Clock::now() - stillSince >= std::chrono::seconds(2);
    double seek = g_seekTo.exchange(-1);
    if (seek >= 0)
      lostAt = -2;
    else if (lost && (still || at <= 0) && Clock::now() >= retryAt)
    {
      if (Clock::now() - lostSince > LOST_MAX)
      {
        Fail("the connection was lost");
        break;
      }
      seek = g_pos;
    }
    bool reload = false;
    if (const int to = g_audioReq.exchange(-1); to >= 0 && audio)
    {
      const IsaStream before = *audio;
      const int was = g_state;
      if (g_state == VID_PLAYING || g_state == VID_PAUSED)
        g_state = VID_LOADING;
      const bool done = isa.Audios()[to].id != before.id && isa.SwitchAudio(isa.Audios()[to].id);
      if (done)
      {
        reload = !SameAudio(before, *audio);
        if (seek < 0)
          seek = g_pos;
      }
      else
        g_state = was;
      std::fprintf(stderr, "[video] audio %d: %s\n", to, !done ? "not changed" : reload ? "changed, player reloaded" : "changed");
      std::lock_guard<std::mutex> l(g_trackMu);
      for (int i = 0; i < g_tracks.naudio; ++i)
        if (isa.Audios()[i].id == audio->id)
          g_tracks.audio = i;
      if (!done && isa.Audios()[to].id != before.id)
        ++g_tracks.audioFailed;
    }
    if (seek >= 0)
    {
      g_pos = seek;
      drop();
      if (reload)
      {
        // the TV's player is told the audio's format once, as it loads
        player = std::make_unique<StarfishPlayer>();
        if (!player->Load(*video, audio, g_windowId, g_appId))
        {
          Fail("the TV's player refused the stream");
          break;
        }
        pauseAgain = paused;
      }
      else
        player->Flush();
      if (seek < fedTo)
        isa.ForgetLoaded();
      fedTo = seek;
      g_wetAt = Clock::now(); // (SeekTime waits for the first download)
      const bool moved = isa.SeekTime(seek);
      if (eos && !paused && !reload)
        player->Play(); // (it stopped at the end)
      eos = !moved;
      if (lost && moved)
        std::fprintf(stderr, "[video] the stream goes on\n");
      lost = false;
      if (!moved)
        lose();
      if (g_state == VID_ENDED || (g_state == VID_LOADING && paused && !reload))
        g_state = paused ? VID_PAUSED : VID_PLAYING;
      if (!moved)
        g_state = VID_LOADING;
    }
    if (pauseAgain && player->Loaded() && player->PositionSeconds() > 0)
    {
      pauseAgain = false; // (a new one starts by itself)
      if (paused)
        player->Pause();
    }
    const bool ready = player->Loaded() && (paused || player->PositionSeconds() > 0);
    const int pr = ready ? g_pauseReq.exchange(-1) : -1;
    if (pr >= 0 && (pr == 1) != paused && (pr ? player->Pause() : player->Play()))
    {
      paused = pr == 1;
      if (g_state == VID_PLAYING || g_state == VID_PAUSED)
        g_state = paused ? VID_PAUSED : VID_PLAYING;
    }
    // The TV's player may not tell of the end when little was left to play (a seek to the last second).
    if (!lost && (player->Ended() || (still && at > 0)))
    {
      if (g_state == VID_LOADING)
      {
        Fail("the stream ended before anything played");
        break;
      }
      g_state = VID_ENDED;
    }
    if (player->Loaded() && player->PositionSeconds() > 0)
    {
      if (g_seekTo < 0)
        g_pos = player->PositionSeconds();
      if (lost && still)
        g_state = VID_LOADING;
      else if (g_state == VID_LOADING)
        g_state = paused ? VID_PAUSED : VID_PLAYING;
    }

    if (eos || !player->Loaded())
    {
      if (!lost || Clock::now() - stillSince < DRY_AFTER)
        g_wetAt = Clock::now();
      std::this_thread::sleep_for(std::chrono::milliseconds(20));
      continue;
    }
    const double pos = player->PositionSeconds();
    if (g_state != VID_PLAYING || (pos > 0 && fedTo - pos > DRY_LEFT))
      g_wetAt = Clock::now();
    if (!pending)
    {
      if (queue.empty())
        pending = isa.Read();
      else
      {
        pending = queue.front();
        queue.pop_front();
      }
      if (!pending)
      {
        eos = true;
        if (g_dur <= 0 || fedTo >= g_dur - END_MARGIN)
          player->EndOfStream();
        else
          lose();
        continue;
      }
      if (pending->iStreamId == DEMUX_SPECIALID_STREAMCHANGE)
      {
        isa.ReopenStreams(); // (again, where LoadSubtitle did: nothing happens)
        isa.RefreshStreams();
        g_height = Lines(*video);
        player->VideoChanged();
      }
      const bool known = (video && pending->iStreamId == video->id) ||
                         (audio && pending->iStreamId == audio->id);
      if (!known || !pending->pData || pending->iSize <= 0)
      {
        IsaHost::Free(pending);
        pending = nullptr;
        continue;
      }
    }
    if (player->Feed(*pending, pending->iStreamId == video->id))
    {
      if (pending->iStreamId == video->id && pending->pts > 0)
        fedTo = pending->pts / 1e6;
      IsaHost::Free(pending);
      pending = nullptr;
    }
    else
      std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  drop();
  player->Unload();
  isa.Close();
}
// The TV asks before its screen saver starts: not over a film that plays or loads. The answer carries the request's
// own timestamp.
#define POWER "luna://com.webos.service.tvpower/power/"
void OnScreenSaver(const char* payload)
{
  cJSON* j = cJSON_Parse(payload);
  const char* state = cJSON_GetStringValue(cJSON_GetObjectItem(j, "state"));
  if (char* at = cJSON_PrintUnformatted(cJSON_GetObjectItem(j, "timestamp")); at && state && !std::strcmp(state, "Active"))
  {
    const bool hold = g_state == VID_PLAYING || g_state == VID_LOADING;
    char b[256];
    std::snprintf(b, sizeof b, "{\"clientName\":\"%s\",\"ack\":%s,\"timestamp\":%s}", g_appId.c_str(),
                  hold ? "false" : "true", at);
    plat_luna_send(POWER "responseScreenSaverRequest", b);
    std::fprintf(stderr, "[video] screen saver asked: %s\n", hold ? "held" : "let through");
    cJSON_free(at);
  }
  else
  {
    std::fprintf(stderr, "[video] screen saver message: %.120s\n", payload);
    cJSON_free(at);
  }
  cJSON_Delete(j);
}
} // namespace

extern "C" {

int video_init(const char* appId)
{
  IsaSetAbortFlag(&g_stop);
  g_appId = appId;
  char* base = SDL_GetBasePath();
  g_appDir = base ? base : "./";
  SDL_free(base);
  while (!g_appDir.empty() && g_appDir.back() == '/')
    g_appDir.pop_back();
  // webOS 5+: the video plane follows an exported window of ours (the TV's SDL has the call)
  using CreateExported = const char* (*)(int);
  auto create = reinterpret_cast<CreateExported>(dlsym(RTLD_DEFAULT, "SDL_webOSCreateExportedWindow"));
  const char* id = create ? create(0) : nullptr;
  if (!id || !*id)
  {
    std::fprintf(stderr, "[video] no exported window: no playback on this TV\n");
    return 0;
  }
  g_windowId = id;
  std::fprintf(stderr, "[video] exported window %s\n", id);
  return 1;
}

void video_set_surface(int w, int h)
{
  using SetExported = SDL_bool (*)(const char*, SDL_Rect*, SDL_Rect*);
  auto set = reinterpret_cast<SetExported>(dlsym(RTLD_DEFAULT, "SDL_webOSSetExportedWindow"));
  if (!set || g_windowId.empty())
    return;
  SDL_Rect src{0, 0, w, h}, dst{0, 0, w, h};
  set(g_windowId.c_str(), &src, &dst);
}

void video_unload(void)
{
  if (g_worker.joinable())
  {
    g_stop = true;
    g_worker.join();
  }
  g_stop = false;
  g_cdmWait = false;
  g_state = VID_IDLE;
  g_pos = g_dur = g_loaded = 0;
  g_height = 0;
  std::lock_guard<std::mutex> l(g_trackMu);
  for (auto& [i, v] : g_subs)
    vtt_free(v);
  g_subs.clear();
  g_tracks = NO_TRACKS;
}

void video_load(const VidSource* s)
{
  video_unload();
  if (g_windowId.empty())
  {
    Fail("this TV has no video window for apps");
    return;
  }
  {
    std::lock_guard<std::mutex> l(g_errMu);
    g_err.clear();
  }
  Source src{s->manifest ? s->manifest : "", s->license ? s->license : "",
             s->headers ? s->headers : "", s->start, s->audio ? s->audio : "",
             s->subs ? s->subs : "", s->maxHeight};
  g_seekTo = -1;
  g_audioReq = -1;
  g_subReq = false;
  g_pauseReq = -1;
  g_pos = s->start;
  g_state = VID_LOADING;
  g_worker = std::thread(Run, std::move(src));
}

void video_play(void) { g_pauseReq = 0; }
void video_pause(void) { g_pauseReq = 1; }
void video_seek(double sec)
{
  const double d = g_dur.load();
  const double to = sec < 0 ? 0 : (d > 0 && sec > d - 1 ? d - 1 : sec);
  g_seekTo = to;
  g_pos = to;
}
void video_tracks(VidTracks* out)
{
  std::lock_guard<std::mutex> l(g_trackMu);
  *out = g_tracks;
}
void video_set_audio(int i)
{
  std::lock_guard<std::mutex> l(g_trackMu);
  if (i < 0 || i >= g_tracks.naudio || i == g_tracks.audio)
    return;
  g_tracks.audio = i;
  g_audioReq = i;
}
void video_set_sub(int i)
{
  std::lock_guard<std::mutex> l(g_trackMu);
  if (i < -1 || i >= g_tracks.nsubs)
    return;
  g_tracks.sub = i;
  g_subReq = true;
}
void video_sub_text(char* out, size_t cap, double delay)
{
  std::lock_guard<std::mutex> l(g_trackMu);
  out[0] = 0;
  if (const auto it = g_subs.find(g_tracks.sub); it != g_subs.end())
    vtt_at(it->second, g_pos - delay, out, cap);
}
double video_time(void) { return g_pos; }
double video_duration(void) { return g_dur; }
double video_loaded(void) { return g_loaded; }
int video_starved(void) { return g_state == VID_PLAYING && Clock::now() - g_wetAt.load() >= DRY_AFTER; }
int video_height(void) { return g_height; }
int video_lines(int* out, int max) { return g_state == VID_IDLE ? 0 : IsaVideoLines(out, max); }
VidState video_state(void) { return static_cast<VidState>(g_state.load()); }
const char* video_error(void)
{
  static std::string copy;
  std::lock_guard<std::mutex> l(g_errMu);
  copy = g_err;
  return copy.c_str();
}
int video_waiting_cdm(void) { return g_cdmWait; }
int video_live(void) { return g_state != VID_IDLE && g_state != VID_ERROR; }
void video_pump(void)
{
  static bool asked = false;
  if (asked || !video_live())
    return;
  asked = true;
  char b[160];
  std::snprintf(b, sizeof b, "{\"subscribe\":true,\"clientName\":\"%s\"}", g_appId.c_str());
  if (!plat_luna_subscribe(POWER "registerScreenSaverRequest", b, OnScreenSaver))
    std::fprintf(stderr, "[video] no screen saver requests\n");
}
}
