/* SPDX-License-Identifier: GPL-3.0-only */
/* Everything that talks to cavea.plus: the session (signed in with the account's e-mail and password, kept as the
   site's cookies), the home rows, a title with its episodes, and an episode's Widevine stream. Answers come back on
   the main thread (from net_pump / cavea_pump). Never logs a cookie, a password or a body. */
#ifndef CAVEA_CAVEA_H
#define CAVEA_CAVEA_H
#include "video/video.h"
#include <stddef.h>

#define CAVEA_SITE "https://cavea.plus"
#define CAVEA_API CAVEA_SITE "/api/v1"

typedef struct {
  char id[40], slug[96], name[192], poster[256], banner[256], type[16] /* "series", "movie"... */, label[48];
  char desc[1024]; /* (Georgian: 3 bytes a letter) */
  int year;
  float progress;     /* Continue Watching: 0..1 of the episode watched */
  char episodeId[40]; /* Continue Watching: the episode to go on with */
  char historyId[40]; /* Continue Watching: its progress entry (cavea_drop_progress) */
  char access[8];     /* "AVOD" free, "SVOD" with a subscription, "EST" bought one by one */
  int bought;         /* EST: the account has it */
} CvTitle;
typedef struct { char title[128], slug[96]; CvTitle *items; int n; int cont /* Continue Watching */; } CvRow;
typedef struct { CvRow *rows; int n; } CvHome;

typedef struct {
  char id[40], name[128], thumb[256], description[512];
  int season, episode;
  double duration;     /* seconds, 0 unknown */
  double creditsStart; /* seconds, 0 unknown */
  int soon;            /* not out yet ("CS") */
  /* the profile's history with it (signed in): where it was left, 0..1 of it, when (ISO 8601, "" never) */
  double at; float progress; char updated[32];
} CvEpisode;
typedef struct {
  CvTitle t;
  char description[2048], genres[192], meta[160];
  CvEpisode *eps; int neps;
} CvDetail;

void cavea_init(void);
void cavea_pump(void); /* per frame */

/* ---- the session ---- */
int cavea_signed_in(void);
const char *cavea_user_name(void); /* the profile's name, "" before it is known */
#define CV_MAX_PROFILES 8
typedef struct { char id[48], name[64]; } CvProfile;
const CvProfile *cavea_profiles(int *n); /* the account's profiles (known once the user is fetched) */
const char *cavea_profile_id(void);      /* the one in use, "" none */
unsigned cavea_profile_serial(void);     /* changes with the profile in use */
typedef void (*CvDone)(int ok, const char *err, void *ud);
void cavea_login(const char *email, const char *password, CvDone cb, void *ud);
void cavea_fetch_user(CvDone cb, void *ud); /* the profile in use; ok 0 + err "signed out" when the session is gone */
void cavea_logout(void);
void cavea_choose_profile(const char *id, CvDone cb, void *ud); /* the profile in use from now on */

/* ---- the catalog ---- */
void cavea_home(void (*cb)(CvHome *home, void *ud), void *ud); /* NULL on failure; the callee owns the result */
void cavea_home_free(CvHome *h);
void cavea_continue(void (*cb)(CvRow *row, void *ud), void *ud); /* the profile's Continue Watching; NULL on failure */
void cavea_drop_progress(const char *historyId, CvDone cb, void *ud); /* off Continue Watching, as the website's history page does */
void cavea_row_free(CvRow *r);
void cavea_title(const char *slug, void (*cb)(CvDetail *d, void *ud), void *ud);
void cavea_detail_free(CvDetail *d);
void cavea_image_url(const char *path, char *out, size_t cap); /* "/static/..." -> a full address */

/* ---- playback ---- */
/* a watch of one episode, for the progress Cavea keeps */
typedef struct {
  char session[64], episodeId[40], movieId[40], language[32], caption[96];
  double at, progress, creditsStart; /* where it was left before, 0..1 of it, the credits (0 unknown) */
  double introStart, introEnd;       /* introEnd 0: unknown */
} CvWatch;
/* the episode's Widevine stream (starts a watch session at Cavea): src's strings live until the next call */
void cavea_episode_stream(const char *episodeId, void (*cb)(const VidSource *src, const CvWatch *w, const char *err, void *ud), void *ud);
/* where a watch starts again, as the website decides: from the start once finished or in the credits */
double cavea_resume_at(double at, double progress, double creditsStart);
int cavea_finished(const CvEpisode *e);
/* the index in eps to go on with: the episode watched last, or once finished the next one out */
int cavea_resume_episode(const CvEpisode *eps, int n);
/* tells Cavea how far the watch got: at seconds of dur, the played spans "start end"; now: block until sent
   (the app is closing) */
void cavea_progress(const CvWatch *w, double at, double dur, const char *const *spans, int nspans, int now);
#endif
