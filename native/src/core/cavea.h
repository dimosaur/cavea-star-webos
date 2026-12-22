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
  float at;           /* and how far into it, in seconds */
  char episodeId[40]; /* Continue Watching: the episode to go on with */
  char historyId[40]; /* Continue Watching: its progress entry (cavea_drop_progress) */
  char access[8];     /* "AVOD" free, "SVOD" with a subscription, "EST" bought one by one */
  int bought;         /* EST: the account has it */
  float imdb;         /* 0 none */
  int minutes;        /* a film's length, 0 unknown (a series has none) */
  char target[96];    /* a row's picture card: the list it leads to, "" once it has that list's title */
  int card;           /* such a card: the poster is its own picture */
  int listed;         /* a title opened: on the profile's watchlist */
} CvTitle;
typedef struct { char title[128], slug[96]; CvTitle *items; int n; int cont /* Continue Watching */; } CvRow;
typedef struct { CvRow *rows; int n; } CvHome;

typedef struct {
  char id[40], name[128], thumb[256], description[512];
  int season, episode;
  double creditsStart; /* seconds, 0 unknown */
  int soon;            /* not out yet ("CS") */
  char access[8]; int bought; /* as a title's: one episode can need a subscription in a free series */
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
const char *cavea_user_email(void); /* the account's, "" before it is known */
#define CV_MAX_PROFILES 8
typedef struct { char id[48], name[192], avatar[320] /* its picture's address, "" none */, key[256] /* as cavea.plus names that */; int kids; } CvProfile;
const CvProfile *cavea_profiles(int *n); /* the account's profiles (known once the user is fetched) */
const char *cavea_profile_id(void);      /* the one in use, "" none */
unsigned cavea_profile_serial(void);     /* changes with the profile in use, and signed out */
unsigned cavea_account_serial(void);     /* changes when an account is signed in or out */
typedef void (*CvDone)(int ok, const char *err, void *ud);
void cavea_login(const char *email, const char *password, CvDone cb, void *ud);
void cavea_need_user(void); /* asked again when it is not known (no connection at the start) */
void cavea_fetch_user(CvDone cb, void *ud); /* the profile in use; ok 0 + err "Signed out" when the session is gone */
void cavea_logout(void);
void cavea_choose_profile(const char *id, CvDone cb, void *ud); /* the profile in use from now on */
#define CV_PROFILES_ALLOWED 5 /* the website offers no more */
#define CV_AVATARS 5          /* its own pictures, "avatar-1" to "avatar-5" */
void cavea_avatar_url(const char *avatar, char *out, size_t cap); /* a profile's "avatar": one of those, or a picture's address */
void cavea_add_profile(const char *name, int avatar /* 1.. */, CvDone cb, void *ud); /* then cavea_profiles has it */
void cavea_edit_profile(const char *id, const char *name, int avatar /* 0: the one it has */, CvDone cb, void *ud);
void cavea_delete_profile(const char *id, CvDone cb, void *ud); /* not the one in use */

typedef struct { char name[64], quality[24]; int devices, profiles /* 0: no limit */, adFree; } CvPlan;
void cavea_plan(void (*cb)(const CvPlan *p, void *ud), void *ud); /* what the account is subscribed to; NULL on failure */
int cavea_subscribed(void); /* 1 a paid plan, 0 the free one, -1 not known */
typedef enum { CV_OPEN, CV_SUBSCRIBE, CV_BUY } CvLock;
CvLock cavea_lock(const CvEpisode *e); /* what the account lacks to watch it; CV_OPEN also while its plan is not known (cavea.plus decides) */
/* where the account is signed in, this device first, then the latest */
typedef struct { char id[64], agent[256], profile[64]; long long last; /* seconds since 1970, 0 unknown */ int current; } CvSession;
void cavea_sessions(void (*cb)(CvSession *s, int n, void *ud), void *ud); /* NULL on failure; the callee owns them */
void cavea_session_end(const char *id, CvDone cb, void *ud); /* signs that one out; NULL: all but this device */

/* ---- the catalog ---- */
void cavea_home(void (*cb)(CvHome *home, void *ud), void *ud); /* NULL on failure; the callee owns the result */
void cavea_home_free(CvHome *h);
void cavea_continue(void (*cb)(CvRow *row, void *ud), void *ud); /* the profile's Continue Watching; NULL on failure */
void cavea_drop_progress(const char *historyId, CvDone cb, void *ud); /* off Continue Watching, as the website's history page does */
void cavea_row_free(CvRow *r);
int  cavea_watchlist_any(void); /* something is on the profile's, as far as known (kept between starts) */
void cavea_watchlist_check(CvDone cb, void *ud); /* asks whether there is */
void cavea_watchlist(void (*cb)(CvTitle *items, int n, void *ud), void *ud); /* the profile's, all of it; NULL on failure; the callee owns the items */
void cavea_watchlist_set(const char *titleId, int on, void (*cb)(int ok, int on, const char *err, void *ud), void *ud); /* on it or off it; on: how it is now */
void cavea_title(const char *slug, void (*cb)(CvDetail *d, void *ud), void *ud);
void cavea_detail_free(CvDetail *d);
/* the Films and Series lists: filtered and sorted by cavea.plus ("" = any) */
typedef struct {
  const char *type;    /* "movie", "series" */
  const char *genre, *country, *dub, *access;
  const char *order;   /* "newest", "date", "rating", "imdb" */
  int scored;          /* only the titles with an IMDb score */
  int offset, limit;   /* (it gives 100 at most) */
} CvQuery;
void cavea_list(const CvQuery *q, void (*cb)(CvTitle *items, int n, int total, void *ud), void *ud); /* NULL on failure; the callee owns the items */
/* the titles these words find (signed in only); items NULL on failure; the callee owns them */
void cavea_search(const char *words, void (*cb)(CvTitle *items, int n, int total, void *ud), void *ud);
typedef struct { char id[40], name[64]; int used; } CvOption;
typedef struct { CvOption *genres, *countries, *dubs; int ngenres, ncountries, ndubs, free, subscription, buy; } CvOptions;
/* what a list can be filtered by, only what some title of it has */
void cavea_options(const char *type, void (*cb)(CvOptions *o, void *ud), void *ud); /* the callee owns the result */
void cavea_options_free(CvOptions *o);
void cavea_image_url(const char *path, char *out, size_t cap); /* "/static/..." -> a full address */

/* ---- playback ---- */
/* a watch of one episode, for the progress Cavea keeps */
typedef struct {
  char session[64], episodeId[40], movieId[40], language[32], caption[96];
  double at, progress, creditsStart; /* where it was left before, 0..1 of it, the credits (0 unknown) */
  double introStart, introEnd;       /* introEnd 0: unknown */
} CvWatch;
/* the episode's Widevine stream (starts a watch session at Cavea): src's strings live until the next call */
#define CV_NEEDS_PLAN "Subscribe on cavea.plus to watch this" /* its errs for an episode the account may not watch */
#define CV_NOT_OPENED "The episode could not be opened"
const char *cavea_stream_headers(void); /* for a stream opened again: the session as it is now */
void cavea_episode_stream(const char *episodeId, void (*cb)(const VidSource *src, const CvWatch *w, const char *err, void *ud), void *ud);
/* where a watch starts again, as the website decides: from the start once finished or in the credits */
double cavea_resume_at(double at, double progress, double creditsStart);
int cavea_finished(const CvEpisode *e);
int cavea_fmt_length(char *b, size_t cap, int minutes); /* "1 h 16 min"; as snprintf */
double cavea_left(const CvEpisode *e); /* seconds left of one begun, 0 unknown */
/* the index in eps to go on with: the episode watched last, or once finished the next one out */
int cavea_resume_episode(const CvEpisode *eps, int n);
/* tells Cavea how far the watch got: at seconds of dur, the played spans "start end"; now: block until sent
   (the app is closing) */
void cavea_progress(const CvWatch *w, double at, double dur, const char *const *spans, int nspans, int now);
int cavea_untracked(const char *episodeId); /* Cavea keeps nothing of it: the last answer said so */
#endif
