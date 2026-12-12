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
Screen *title_screen(void);  /* params: a CvTitle (an episodeId in it: that episode plays at once) */
Screen *player_screen(void); /* params: a PlayerParams */
void player_next_failed(void); /* the episode asked for could not be opened: this one goes on */
Screen *login_screen(void);
Screen *settings_screen(void);
#endif
