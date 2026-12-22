/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef CAVEA_SCREENS_H
#define CAVEA_SCREENS_H
#include "core/app.h"
#include "core/cavea.h"
#include "video/video.h"

typedef struct {
  VidSource src; /* its strings are copied by the player as it opens */
  char title[192], sub[128] /* "S1:E3", "" a film */, epName[128];
  CvWatch w;                 /* the progress kept at Cavea: none with an empty episodeId */
  char next[96];             /* the episode after it ("S1 E4"), "" none */
  void (*playNext)(void);    /* opens it (the title page fetches its stream, then replaces the player) */
  const CvEpisode *eps; int neps, ep; /* all of them and the one playing: the title page's own, there as long as the player is */
  void (*playEp)(int i);     /* opens another, as playNext */
} PlayerParams;

void screens_init(void); /* registers every screen and opens the first */
Screen *home_screen(void);
Screen *films_screen(void);
Screen *series_screen(void);
Screen *watchlist_screen(void);
Screen *title_screen(void);  /* params: a CvTitle (an episodeId in it: that episode plays at once) */
Screen *player_screen(void); /* params: a PlayerParams */
void player_next_failed(void); /* the episode asked for could not be opened: this one goes on */
Screen *login_screen(void);
unsigned home_rows(int again); /* its rows brought up to date (the language, the account, the profile; again: after a failure too); another number when they change */
const CvTitle *home_first(void); /* Home's first title with a banner: what is being watched, where there is any (NULL before it is here) */
int home_still(void); /* Home from its top, at rest, into the target being drawn (0 before it is here) */
Screen *studio_screen(void); /* params: an int, ST_HOME or ST_PLAYER (studio.h) */
/* the player's own pieces, for Player Studio */
float player_pill_w(const char *label, const char *icon);
void player_pill(const char *label, const char *icon, float x, float y, int focus, float fill);
void player_bar(double at, double length, double loaded, double credits, int focus, float knob, const char *seek, float seekA);
void player_clock(double left); /* the time, and when it ends (left 0: not known) */
int player_seek_step(void);
void player_seek_text(double by, char *out, size_t cap); /* "+10s" */
Screen *search_screen(void);
Screen *settings_screen(void);
#endif
