/* SPDX-License-Identifier: GPL-3.0-only */
/* The Mac preview has no Widevine path: a clock that runs as a film would, so the player's controls can be
   worked on. */
#include "video/video.h"
#include "core/vtt.h"
#include "ui/gfx.h"
#include <SDL2/SDL.h>
#include <stdio.h>
#include <string.h>

static VidState st;
static double pos, dur, at;
static const VidTracks NONE = { .audio = -1, .sub = -1 };
static VidTracks tracks = { .audio = -1, .sub = -1 };
static Vtt *cues;
static const char SAMPLE[] = "WEBVTT\n\n1\n00:00.000 --> 12:40.000 line:90%\n- <i>First &amp; second</i>\n- Ուր ես գնում, Dəniz?\n\n"
                             "12:40.000 --> 45:00.000\nA line long enough to need a second row on the screen, as films from another language sometimes have when people talk fast\n";
static double now(void) { return SDL_GetPerformanceCounter() / (double)SDL_GetPerformanceFrequency(); }
static void settle(void) { if (st == VID_PLAYING) { double t = now(); pos += t - at; at = t; if (pos >= dur) { pos = dur; st = VID_ENDED; } } }

int video_init(const char *appId) { (void)appId; return 1; }
void video_load(const VidSource *s) {
  fprintf(stderr, "[video] stand-in plays %s from %.0f s\n", s->manifest, s->start);
  st = VID_PLAYING; pos = s->start; dur = 45 * 60; at = now();
  tracks = (VidTracks){ .naudio = 2, .audio = s->audio && !strcmp(s->audio, "ru") ? 0 : 1, .nsubs = 2, .sub = -1,
                        .audioLang = { "ru", "ka" }, .subLang = { "hy", "az" } };
  for (int i = 0; s->subs && i < tracks.nsubs; i++) if (!strcmp(s->subs, tracks.subLang[i])) tracks.sub = i;
  if (!cues) cues = vtt_parse(SAMPLE, sizeof SAMPLE - 1);
}
void video_unload(void) { st = VID_IDLE; pos = dur = 0; tracks = NONE; }
void video_play(void) { if (st == VID_PAUSED) { at = now(); st = VID_PLAYING; } }
void video_pause(void) { settle(); if (st == VID_PLAYING) st = VID_PAUSED; }
void video_seek(double sec) { settle(); pos = sec < 0 ? 0 : sec > dur ? dur : sec; at = now(); }
void video_tracks(VidTracks *out) { *out = tracks; }
void video_set_audio(int i) { tracks.audio = i; }
void video_set_sub(int i) { tracks.sub = i; }
void video_sub_text(char *out, size_t cap, double delay) { vtt_at(tracks.sub >= 0 ? cues : NULL, video_time() - delay, out, cap); }
double video_time(void) { settle(); return pos; }
double video_duration(void) { return dur; }
VidState video_state(void) { settle(); return st; }
const char *video_error(void) { return ""; }
int video_waiting_cdm(void) { return 0; }
int video_live(void) { return 0; }
void video_set_surface(int w, int h) { (void)w; (void)h; }
void video_pump(void) {}

/* gfx_hole on the Mac: no plane under the window, so the box gets a stand-in picture */
void video_mac_hole(float x, float y, float w, float h, float r, float a) {
  gfx_rrect_v(x, y, w, h, r, RGBA(40, 34, 60, (int)(255 * a)), RGBA(18, 14, 28, (int)(255 * a)));
}
