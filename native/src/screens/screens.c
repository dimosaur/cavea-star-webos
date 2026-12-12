/* SPDX-License-Identifier: GPL-3.0-only */
#include "screens/screens.h"
#include "core/cavea.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void user_checked(int ok, const char *err, void *ud) { (void)ok; (void)err; (void)ud; }

#ifdef SB_MAC
static void dev_play(int i) { (void)i; }
#endif

void screens_init(void) {
  app_register(SCR_HOME, home_screen());
  app_register(SCR_TITLE, title_screen());
  app_register(SCR_PLAYER, player_screen());
  app_register(SCR_LOGIN, login_screen());
  app_register(SCR_SETTINGS, settings_screen());
  cavea_init();
  if (cavea_signed_in()) cavea_fetch_user(user_checked, NULL); /* the profile, and whether the session still holds */
  app_replace(SCR_HOME, NULL);
#ifdef SB_MAC
  if (getenv("CAVEA_DEV_TITLE")) { /* development: a title by its slug */
    CvTitle t; memset(&t, 0, sizeof t); snprintf(t.slug, sizeof t.slug, "%s", getenv("CAVEA_DEV_TITLE"));
    app_go(SCR_TITLE, &t);
  }
  if (getenv("CAVEA_DEV_LOGIN")) app_go(SCR_LOGIN, NULL); /* development: the sign-in, signed in or not */
  if (getenv("CAVEA_DEV_PLAYER")) { /* development: the player's controls over the Mac stand-in */
    static CvEpisode eps[26];
    for (int i = 0; i < 26; i++) {
      CvEpisode *e = &eps[i];
      e->season = i < 14 ? 1 : 2; e->episode = i < 14 ? i + 1 : i - 13; e->duration = 2700; e->soon = i == 25;
      snprintf(e->id, sizeof e->id, "%d", i); snprintf(e->name, sizeof e->name, "%s", i % 3 ? "The Long Way Round" : "ძალიან გრძელი სახელი, რომელიც ერთ ხაზზე ვერ ეტევა");
      if (i < 3) { e->progress = i < 2 ? 1 : 0.28f; e->at = e->progress * e->duration; }
    }
    const char *at = getenv("CAVEA_DEV_AT"), *cr = getenv("CAVEA_DEV_CREDITS");
    PlayerParams p = { .src = { .manifest = "stand-in", .start = at ? atof(at) : 754 }, .eps = eps, .neps = 26, .ep = 2, .playEp = dev_play, .title = "Changing Signs", .sub = "S1:E3", .epName = "The Long Way Round",
                       .w = { .creditsStart = cr ? atof(cr) : 790, .introStart = 24, .introEnd = 108 }, .next = "Episode 4", .playNext = player_next_failed };
    app_go(SCR_PLAYER, &p);
  }
#endif
}
