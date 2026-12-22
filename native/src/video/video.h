/* SPDX-License-Identifier: GPL-3.0-only */
/* Playback behind one small interface. webOS: inputstream.adaptive (DASH + the TV's Widevine CDM) feeding the
   TV's media pipeline, the picture on the video plane under the app's transparent window. Mac: a stand-in that
   only runs a clock, for working on the screens. */
#ifndef CAVEA_VIDEO_H
#define CAVEA_VIDEO_H
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef enum { VID_IDLE = 0, VID_LOADING, VID_PLAYING, VID_PAUSED, VID_ENDED, VID_ERROR } VidState;
typedef struct {
  const char *manifest; /* DASH manifest URL */
  const char *license;  /* Widevine license URL, NULL for a clear stream */
  const char *headers;  /* every request's headers, "Name=value&..." with URL-encoded values; NULL none */
  double start;         /* seconds */
  /* languages ("ka", "en"): the audio to start with (one not there: Georgian, else the first), the subtitles ("" none) */
  const char *audio, *subs;
  int maxHeight;        /* the quality chosen (1080, 720...): the film's nearest at most, kept; 0 Auto, as the connection carries */
} VidSource;
#define VID_MAX_TRACKS 8
typedef struct {
  int naudio, audio; /* the one heard */
  int nsubs, sub;    /* the one shown, -1 none */
  int audioFailed, subFailed; /* up by one each time a change could not be made (audio, sub then say what is on) */
  char audioLang[VID_MAX_TRACKS][12], subLang[VID_MAX_TRACKS][12];
} VidTracks;
int video_init(const char *appId);
void video_load(const VidSource *src);
void video_unload(void);
void video_play(void);
void video_pause(void);
void video_seek(double sec);
void video_tracks(VidTracks *out); /* known once the duration is */
void video_set_audio(int i);
void video_set_sub(int i);        /* -1 none */
void video_sub_text(char *out, size_t cap, double delay); /* the subtitles to show now, "" none; delay: seconds later than their times */
double video_time(void);
double video_duration(void); /* 0 while unknown */
double video_loaded(void);    /* downloaded up to here, 0 while unknown */
int video_starved(void);      /* playing, but nothing is left to show: it goes on as soon as more is downloaded */
int video_height(void);      /* the picture's lines now (as its quality is named: 1920x800 is 1080), 0 while unknown */
int video_lines(int *out, int max); /* the film's qualities in lines, highest first: how many, 0 while unknown */
VidState video_state(void);
const char *video_error(void);
int video_waiting_cdm(void); /* loading, held up by the TV's copy protection still starting */
int video_live(void); /* the video plane is in use: the page is drawn see-through */
void video_set_surface(int w, int h);
void video_pump(void); /* per frame */
#ifdef __cplusplus
}
#endif
#endif
