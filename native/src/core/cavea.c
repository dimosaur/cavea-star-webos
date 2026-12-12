/* SPDX-License-Identifier: GPL-3.0-only */
#include "core/cavea.h"
#include "core/json.h"
#include "core/net.h"
#include "core/store.h"
#include "core/tr.h"
#include "core/ua.h"
#include "cJSON.h"
#include <SDL2/SDL.h>
#include <curl/curl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* the site's cookies as one "a=1; b=2" line, and the profile in use */
static char jar[4096], profileId[48], userName[96];
static const char *lang(void) { return store_get("contentLang", "en"); }

static void api_headers(char *out, size_t cap) {
  snprintf(out, cap, "Origin: " CAVEA_SITE "\nReferer: " CAVEA_SITE "/\napp-origin: tizen\nAccept: application/json%s%s",
           jar[0] ? "\nCookie: " : "", jar);
}
static const cJSON *data_of(const cJSON *j) { const cJSON *d = js_obj(j, "data"); return d ? d : j; }

/* a cookie of the line taken over: its new value in place, or added at the end */
static void jar_set(const char *name, size_t nl, const char *val, size_t vl) {
  char out[sizeof jar]; size_t n = 0; int found = 0;
  for (const char *c = jar; *c; ) {
    size_t l = strcspn(c, ";"); int same = l > nl && c[nl] == '=' && !strncmp(c, name, nl);
    int w = same ? snprintf(out + n, sizeof out - n, "%s%.*s=%.*s", n ? "; " : "", (int)nl, name, (int)vl, val)
                 : snprintf(out + n, sizeof out - n, "%s%.*s", n ? "; " : "", (int)l, c);
    if (w < 0 || (size_t)w >= sizeof out - n) return;
    n += (size_t)w; found |= same; c += l; c += strspn(c, "; ");
  }
  if (!found) { int w = snprintf(out + n, sizeof out - n, "%s%.*s=%.*s", n ? "; " : "", (int)nl, name, (int)vl, val); if (w < 0 || (size_t)w >= sizeof out - n) return; }
  snprintf(jar, sizeof jar, "%s", out);
}
/* the session renewed by an answer, as a browser keeps it: only for a request the present session made. A cookie taken
   away is left: a session that ended answers 401 */
static void renewed(const char *headers, char *cookies) {
  if (!jar[0] || !strstr(headers, jar)) return;
  char was[sizeof jar]; snprintf(was, sizeof was, "%s", jar);
  for (char *l = cookies, *nl; (nl = strchr(l, '\n')); l = nl + 1) {
    *nl = 0; size_t pair = strcspn(l, ";"), name = strcspn(l, "=;");
    if (!name || name + 1 >= pair) continue;
    const char *age = strcasestr(l + pair, "max-age="); if (age && atol(age + 8) <= 0) continue;
    jar_set(l, name, l + name + 1, pair - name - 1);
  }
  if (strcmp(was, jar)) { store_set("session", jar); fprintf(stderr, "[cavea] session renewed\n"); }
}
void cavea_init(void) {
  net_on_cookies(renewed);
  snprintf(jar, sizeof jar, "%s", store_get("session", ""));
  snprintf(profileId, sizeof profileId, "%s", store_get("profileId", ""));
}
int cavea_signed_in(void) { return jar[0] != 0; }
const char *cavea_user_name(void) { return userName; }
static void forget(void) {
  jar[0] = profileId[0] = userName[0] = 0;
  store_remove("session"); store_remove("profileId");
}
void cavea_logout(void) {
  if (!jar[0]) return;
  char h[4500]; api_headers(h, sizeof h); net_get_hdr(CAVEA_API "/auth/logout", h, NULL, NULL); /* (the account allows a few devices: this one is given back) */
  forget();
}
void cavea_image_url(const char *path, char *out, size_t cap) {
  if (!path || !*path) { out[0] = 0; return; }
  snprintf(out, cap, "%s%s", strncmp(path, "http", 4) ? CAVEA_SITE : "", path);
}

/* ---- sign-in: its own libcurl handle on a thread, for the cookies the answer sets ---- */
typedef struct { char *body; size_t n; } Buf;
static size_t buf_put(char *p, size_t sz, size_t n, void *ud) {
  Buf *b = ud; size_t add = sz * n; char *nb = realloc(b->body, b->n + add + 1);
  if (!nb) return 0;
  memcpy(nb + b->n, p, add); b->body = nb; b->n += add; b->body[b->n] = 0; return add;
}
static void wipe(char *s, size_t n) { for (volatile char *p = s; n--; p++) *p = 0; } /* (a memset before a free can be left out) */
typedef struct { char *json; size_t jsonCap; CvDone cb; void *ud; int status; char jar[4096]; char err[160]; } Login;
static Login *loginDone;
static SDL_mutex *loginMu;

static int login_thread(void *p) {
  Login *l = p;
  CURL *c = curl_easy_init();
  if (!c) { snprintf(l->err, sizeof l->err, "Sign-in failed"); SDL_LockMutex(loginMu); loginDone = l; SDL_UnlockMutex(loginMu); return 0; }
  Buf b = { 0 };
  struct curl_slist *h = NULL;
  h = curl_slist_append(h, "Content-Type: application/json");
  h = curl_slist_append(h, "Accept: application/json");
  h = curl_slist_append(h, "Origin: " CAVEA_SITE);
  h = curl_slist_append(h, "Referer: " CAVEA_SITE "/");
  curl_easy_setopt(c, CURLOPT_URL, CAVEA_API "/auth/login");
  curl_easy_setopt(c, CURLOPT_POSTFIELDS, l->json);
  curl_easy_setopt(c, CURLOPT_HTTPHEADER, h);
  curl_easy_setopt(c, CURLOPT_USERAGENT, CAVEA_UA);
  curl_easy_setopt(c, CURLOPT_COOKIEFILE, ""); /* the cookie engine on: the answer's cookies are kept */
  curl_easy_setopt(c, CURLOPT_TIMEOUT, 20L);
  curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
  curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, buf_put);
  curl_easy_setopt(c, CURLOPT_WRITEDATA, &b);
#ifdef SB_WEBOS
  curl_easy_setopt(c, CURLOPT_CAPATH, "/etc/ssl/certs");
#endif
  CURLcode rc = curl_easy_perform(c);
  long st = 0; curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &st);
  l->status = rc == CURLE_OK ? (int)st : 0;
  struct curl_slist *ck = NULL;
  if (l->status == 200 && curl_easy_getinfo(c, CURLINFO_COOKIELIST, &ck) == CURLE_OK) {
    size_t n = 0;
    for (struct curl_slist *i = ck; i; i = i->next) { /* Netscape lines: domain, flag, path, secure, expiry, name, value */
      char *f[7] = { 0 }; char line[4096]; snprintf(line, sizeof line, "%s", i->data);
      int k = 0; for (char *s = line, *t; k < 7 && s; s = t, k++) { t = strchr(s, '\t'); if (t) *t++ = 0; f[k] = s; }
      if (k == 7 && f[5][0]) n += snprintf(l->jar + n, n < sizeof l->jar ? sizeof l->jar - n : 0, "%s%s=%s", n ? "; " : "", f[5], f[6]);
    }
    curl_slist_free_all(ck);
  }
  if (l->status != 200) {
    cJSON *j = b.body ? cJSON_Parse(b.body) : NULL;
    const char *m = js_str(j, "message", "");
    snprintf(l->err, sizeof l->err, "%s", l->status == 0 ? "No connection to cavea.plus" : l->status == 429 ? "Too many attempts, try again later"
             : l->status == 401 || l->status == 400 || l->status == 404 ? "Wrong e-mail or password" : *m ? m : "Sign-in failed");
    cJSON_Delete(j);
  } else if (!l->jar[0]) snprintf(l->err, sizeof l->err, "Signed in, but cavea.plus sent no session");
  fprintf(stderr, "[cavea] sign-in: HTTP %d%s\n", l->status, l->jar[0] ? ", session kept" : "");
  free(b.body);
  curl_slist_free_all(h);
  curl_easy_cleanup(c);
  SDL_LockMutex(loginMu); loginDone = l; SDL_UnlockMutex(loginMu);
  return 0;
}

void cavea_login(const char *email, const char *password, CvDone cb, void *ud) {
  if (!loginMu) loginMu = SDL_CreateMutex();
  /* every copy of the password is wiped: the node's before it is freed, the body printed into one buffer */
  cJSON *o = cJSON_CreateObject();
  cJSON_AddStringToObject(o, "email", email);
  cJSON *pw = cJSON_AddStringToObject(o, "password", password);
  Login *l = calloc(1, sizeof *l);
  l->cb = cb; l->ud = ud;
  l->jsonCap = 64 + 6 * (strlen(email) + strlen(password));
  l->json = calloc(1, l->jsonCap);
  int printed = l->json && cJSON_PrintPreallocated(o, l->json, (int)l->jsonCap, 0);
  if (pw && pw->valuestring) wipe(pw->valuestring, strlen(pw->valuestring));
  cJSON_Delete(o);
  SDL_Thread *t = printed ? SDL_CreateThread(login_thread, "login", l) : NULL;
  if (t) { SDL_DetachThread(t); return; }
  if (l->json) { wipe(l->json, l->jsonCap); free(l->json); }
  free(l);
  if (cb) cb(0, "Sign-in failed", ud);
}

static void user_done(int st, const unsigned char *body, size_t len, void *ud);
typedef struct { CvDone cb; void *ud; } Pending;

void cavea_pump(void) {
  if (!loginMu) return;
  SDL_LockMutex(loginMu); Login *l = loginDone; loginDone = NULL; SDL_UnlockMutex(loginMu);
  if (!l) return;
  if (l->jar[0] && l->status == 200) {
    snprintf(jar, sizeof jar, "%s", l->jar); store_set("session", jar); store_flush();
    cavea_fetch_user(l->cb, l->ud); /* the profile next, then the caller hears */
  } else if (l->cb) l->cb(0, l->err, l->ud);
  if (l->json) { wipe(l->json, l->jsonCap); free(l->json); } /* (the password) */
  free(l);
}

/* ---- the profile ---- */
static CvProfile profs[CV_MAX_PROFILES]; static int nprofs; static unsigned profSerial;
static void use_profile(const char *id) {
  if (strcmp(profileId, id)) profSerial++;
  snprintf(profileId, sizeof profileId, "%s", id); store_set("profileId", profileId);
  userName[0] = 0;
  for (int i = 0; i < nprofs; i++) if (!strcmp(profs[i].id, profileId)) snprintf(userName, sizeof userName, "%s", profs[i].name);
}
typedef struct { Pending p; char id[48]; } Choose;
static void chosen_done(int st, const unsigned char *body, size_t len, void *ud) {
  (void)body; (void)len;
  Choose *c = ud;
  int ok = st >= 200 && st < 300;
  if (ok) use_profile(c->id);
  fprintf(stderr, "[cavea] profile chosen: HTTP %d\n", st);
  if (c->p.cb) c->p.cb(ok, ok ? NULL : st == 0 ? "No connection to cavea.plus" : "cavea.plus did not take the profile", c->p.ud);
  free(c);
}
/* the profile in use for this session, as the website's profile page does: the answer's calls (progress, Continue
   Watching) are that profile's */
static void choose(const char *id, CvDone cb, void *ud) {
  Choose *c = calloc(1, sizeof *c); c->p.cb = cb; c->p.ud = ud; snprintf(c->id, sizeof c->id, "%s", id);
  char url[160], h[4500]; snprintf(url, sizeof url, CAVEA_API "/profiles/%s/chosen", id);
  api_headers(h, sizeof h);
  size_t hl = strlen(h); snprintf(h + hl, sizeof h - hl, "\nContent-Type: application/json");
  net_send("PUT", url, h, "{}", 2, 20000, chosen_done, c);
}
static void user_done(int st, const unsigned char *body, size_t len, void *ud) {
  Pending *p = ud;
  cJSON *j = st == 200 ? net_json(body) : NULL;
  const cJSON *d = data_of(j), *user = js_obj(d, "user");
  int ok = user && *js_str(user, "id", "");
  const char *err = NULL;
  if (ok) {
    const char *pid = js_str(d, "chosenProfileId", "");
    if (!*pid) { const cJSON *pr = js_obj(d, "profile"); pid = js_str(pr, "id", ""); }
    const cJSON *e; nprofs = 0;
    cJSON_ArrayForEach(e, js_arr(d, "profiles")) {
      if (nprofs == CV_MAX_PROFILES) break;
      snprintf(profs[nprofs].id, sizeof profs[nprofs].id, "%s", js_str(e, "id", ""));
      snprintf(profs[nprofs].name, sizeof profs[nprofs].name, "%s", js_str(e, "name", ""));
      if (profs[nprofs].id[0]) nprofs++;
    }
    use_profile(pid);
    if (!userName[0]) snprintf(userName, sizeof userName, "%s", js_str(user, "firstName", js_str(user, "name", "")));
    fprintf(stderr, "[cavea] signed in, %d profiles, one %s\n", nprofs, profileId[0] ? "chosen" : "not chosen");
    if (!profileId[0] && nprofs) { /* none chosen yet: the first (the account's own), then the caller hears */
      choose(profs[0].id, p->cb, p->ud);
      net_json_free(j); free(p); return;
    }
  } else if (st == 401) { forget(); err = "signed out"; }
  else err = st == 0 ? "No connection to cavea.plus" : "cavea.plus did not tell who is signed in";
  if (p->cb) p->cb(ok, err, p->ud);
  net_json_free(j); free(p);
}
const CvProfile *cavea_profiles(int *n) { *n = cavea_signed_in() ? nprofs : 0; return profs; }
const char *cavea_profile_id(void) { return profileId; }
unsigned cavea_profile_serial(void) { return profSerial; }
void cavea_choose_profile(const char *id, CvDone cb, void *ud) { choose(id, cb, ud); }
void cavea_fetch_user(CvDone cb, void *ud) {
  Pending *p = calloc(1, sizeof *p); p->cb = cb; p->ud = ud;
  char h[4500]; api_headers(h, sizeof h);
  size_t hl = strlen(h); snprintf(h + hl, sizeof h - hl, "\nContent-Type: application/json");
  net_send("POST", CAVEA_API "/auth/fetch", h, "{}", 2, 20000, user_done, p);
}

/* ---- the catalog ---- */
static void fill_title(CvTitle *t, const cJSON *m) {
  memset(t, 0, sizeof *t);
  snprintf(t->id, sizeof t->id, "%s", js_str(m, "id", ""));
  snprintf(t->slug, sizeof t->slug, "%s", js_str(m, "slug", ""));
  snprintf(t->name, sizeof t->name, "%s", js_str(m, "name", ""));
  cavea_image_url(js_str(m, "poster", ""), t->poster, sizeof t->poster);
  cavea_image_url(js_str(m, "banner", ""), t->banner, sizeof t->banner);
  snprintf(t->type, sizeof t->type, "%s", js_str(m, "movieType", ""));
  snprintf(t->label, sizeof t->label, "%s", js_str(js_obj(m, "label"), "name", ""));
  snprintf(t->desc, sizeof t->desc, "%s", js_str(m, "description", ""));
  t->year = (int)js_num(m, "year", 0);
  snprintf(t->access, sizeof t->access, "%s", js_str(m, "type", ""));
  t->bought = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(m, "bought"));
}

static void fill_history(CvEpisode *x, const cJSON *h) {
  if (!h) return;
  x->at = js_numstr(h, "currentTime", 0);
  x->progress = (float)js_numstr(h, "progress", 0);
  snprintf(x->updated, sizeof x->updated, "%s", js_str(h, "updatedAt", ""));
}

typedef struct { void (*cb)(CvHome *, void *); void *ud; } HomeReq;
static void home_done(int st, const unsigned char *body, size_t len, void *ud) {
  HomeReq *r = ud;
  cJSON *j = st == 200 ? net_json(body) : NULL;
  const cJSON *items = js_arr(data_of(j), "items"), *b;
  CvHome *h = NULL;
  if (items) {
    h = calloc(1, sizeof *h);
    h->rows = calloc(cJSON_GetArraySize(items), sizeof *h->rows);
    cJSON_ArrayForEach(b, items) {
      const cJSON *movies = js_arr(b, "movies"), *m; int n = cJSON_GetArraySize(movies);
      if (!n) continue;
      CvRow *row = &h->rows[h->n++];
      snprintf(row->title, sizeof row->title, "%s", js_str(b, "title", ""));
      snprintf(row->slug, sizeof row->slug, "%s", js_str(b, "slug", ""));
      row->items = calloc(n, sizeof *row->items);
      cJSON_ArrayForEach(m, movies) fill_title(&row->items[row->n++], m);
    }
  } else fprintf(stderr, "[cavea] home: HTTP %d\n", st);
  r->cb(h, r->ud);
  net_json_free(j); free(r);
}
void cavea_home(void (*cb)(CvHome *, void *), void *ud) {
  HomeReq *r = calloc(1, sizeof *r); r->cb = cb; r->ud = ud;
  char url[256], h[4400]; snprintf(url, sizeof url, CAVEA_API "/blocks?lang=%s&supportsCollections=true&limit=20", lang());
  api_headers(h, sizeof h);
  net_get_hdr(url, h, home_done, r);
}
typedef struct { void (*cb)(CvRow *, void *); void *ud; } ContReq;
static void cont_done(int st, const unsigned char *body, size_t len, void *ud) {
  ContReq *r = ud;
  cJSON *j = st == 200 ? net_json(body) : NULL;
  const cJSON *list = cJSON_IsArray(j) ? j : data_of(j), *e;
  if (list && !cJSON_IsArray(list)) { const cJSON *a = js_arr(list, "rows"); list = a ? a : js_arr(list, "items"); }
  CvRow *row = NULL;
  if (list && cJSON_IsArray(list)) {
    row = calloc(1, sizeof *row);
    row->cont = 1;
    snprintf(row->title, sizeof row->title, "%s", tr("Continue watching"));
    row->items = calloc(cJSON_GetArraySize(list) + 1, sizeof *row->items);
    cJSON_ArrayForEach(e, list) {
      const cJSON *m = js_obj(e, "movie");
      if (!m) continue;
      CvTitle *t = &row->items[row->n++];
      fill_title(t, m);
      snprintf(t->episodeId, sizeof t->episodeId, "%s", js_str(e, "currentEpisodeId", ""));
      t->progress = (float)js_numstr(js_obj(e, "watchHistory"), "progress", 0);
      snprintf(t->historyId, sizeof t->historyId, "%s", js_str(js_obj(e, "watchHistory"), "id", ""));
    }
  } else fprintf(stderr, "[cavea] continue watching: HTTP %d\n", st);
  r->cb(row, r->ud);
  net_json_free(j); free(r);
}
void cavea_continue(void (*cb)(CvRow *, void *), void *ud) {
  ContReq *r = calloc(1, sizeof *r); r->cb = cb; r->ud = ud;
  char url[256], h[4400]; snprintf(url, sizeof url, CAVEA_API "/progress/continue_watching?lang=%s", lang());
  api_headers(h, sizeof h);
  net_get_hdr(url, h, cont_done, r);
}
static void dropped(int st, const unsigned char *body, size_t len, void *ud) {
  (void)body; (void)len;
  Pending *p = ud; int ok = st >= 200 && st < 300;
  if (!ok) fprintf(stderr, "[cavea] drop progress: HTTP %d\n", st);
  p->cb(ok, ok ? NULL : st == 0 ? "No connection to cavea.plus" : "cavea.plus did not remove it", p->ud);
  free(p);
}
void cavea_drop_progress(const char *historyId, CvDone cb, void *ud) {
  Pending *p = calloc(1, sizeof *p); p->cb = cb; p->ud = ud;
  char url[160], h[4400]; snprintf(url, sizeof url, CAVEA_API "/progress/%s", historyId);
  api_headers(h, sizeof h);
  net_send("DELETE", url, h, "", 0, 20000, dropped, p);
}
void cavea_row_free(CvRow *r) { if (r) { free(r->items); free(r); } }

void cavea_home_free(CvHome *h) {
  if (!h) return;
  for (int i = 0; i < h->n; i++) free(h->rows[i].items);
  free(h->rows); free(h);
}

typedef struct { void (*cb)(CvDetail *, void *); void *ud; } TitleReq;
static int ep_cmp(const void *a, const void *b) {
  const CvEpisode *x = a, *y = b;
  return x->season != y->season ? x->season - y->season : x->episode - y->episode;
}
static void title_done(int st, const unsigned char *body, size_t len, void *ud) {
  TitleReq *r = ud;
  cJSON *j = st == 200 ? net_json(body) : NULL;
  const cJSON *m = data_of(j);
  CvDetail *d = NULL;
  if (m && *js_str(m, "id", "")) {
    d = calloc(1, sizeof *d);
    fill_title(&d->t, m);
    snprintf(d->description, sizeof d->description, "%s", js_str(m, "description", ""));
    const cJSON *g, *genres = js_arr(m, "genres"); size_t gn = 0;
    cJSON_ArrayForEach(g, genres) gn += snprintf(d->genres + gn, gn < sizeof d->genres ? sizeof d->genres - gn : 0, "%s%s", gn ? " · " : "", js_str(g, "name", ""));
    const cJSON *eps = js_arr(m, "episodes"), *e;
    d->eps = calloc(cJSON_GetArraySize(eps) + 1, sizeof *d->eps);
    cJSON_ArrayForEach(e, eps) {
      CvEpisode *x = &d->eps[d->neps++];
      snprintf(x->id, sizeof x->id, "%s", js_str(e, "id", ""));
      snprintf(x->name, sizeof x->name, "%s", js_str(e, "name", ""));
      snprintf(x->description, sizeof x->description, "%s", js_str(e, "description", ""));
      cavea_image_url(js_str(e, "thumbnail", ""), x->thumb, sizeof x->thumb);
      x->season = (int)js_num(e, "seasonNumber", 0); x->episode = (int)js_num(e, "episodeNumber", 0);
      x->duration = js_numstr(e, "duration", 0);
      x->creditsStart = js_numstr(e, "creditsStart", 0);
      x->soon = !strcmp(js_str(e, "status", ""), "CS");
      fill_history(x, js_obj(e, "watchHistory"));
    }
    qsort(d->eps, d->neps, sizeof *d->eps, ep_cmp);
    size_t mn = 0;
    if (d->t.year) mn += snprintf(d->meta + mn, sizeof d->meta - mn, "%d", d->t.year);
    if (d->neps > 1 && mn < sizeof d->meta) mn += snprintf(d->meta + mn, sizeof d->meta - mn, "%s", mn ? " · " : "");
    if (d->neps > 1 && mn < sizeof d->meta) mn += snprintf(d->meta + mn, sizeof d->meta - mn, tr("%d episodes"), d->neps);
    const char *mpaa = js_str(m, "mpaaRating", "");
    if (*mpaa && mn < sizeof d->meta) snprintf(d->meta + mn, sizeof d->meta - mn, "%s%s", mn ? " · " : "", mpaa);
  } else fprintf(stderr, "[cavea] title: HTTP %d\n", st);
  r->cb(d, r->ud);
  net_json_free(j); free(r);
}
void cavea_title(const char *slug, void (*cb)(CvDetail *, void *), void *ud) {
  TitleReq *r = calloc(1, sizeof *r); r->cb = cb; r->ud = ud;
  char url[512], h[4400], *es = curl_easy_escape(NULL, slug, 0);
  snprintf(url, sizeof url, CAVEA_API "/movies/%s?lang=%s", es ? es : slug, lang());
  curl_free(es);
  api_headers(h, sizeof h);
  net_get_hdr(url, h, title_done, r);
}
void cavea_detail_free(CvDetail *d) { if (d) { free(d->eps); free(d); } }

/* ---- playback ---- */
typedef struct { void (*cb)(const VidSource *, const CvWatch *, const char *, void *); void *ud; } StreamReq;
static char srcManifest[256], srcLicense[256], srcHeaders[16384]; /* (the jar, URL-escaped, can triple) */
static void add_hdr(size_t *n, const char *k, const char *v) {
  char *e = curl_easy_escape(NULL, v, 0);
  if (*n < sizeof srcHeaders) *n += snprintf(srcHeaders + *n, sizeof srcHeaders - *n, "%s%s=%s", *n ? "&" : "", k, e ? e : "");
  curl_free(e);
}
static int has_widevine(const char *s) { /* (SDL_strcasestr is newer than the TV's SDL 2.0.14) */
  for (; *s; s++) if (!strncasecmp(s, "widevine", 8)) return 1;
  return 0;
}
static void stream_done(int st, const unsigned char *body, size_t len, void *ud) {
  StreamReq *r = ud;
  cJSON *j = st == 200 ? net_json(body) : NULL;
  const cJSON *ep = js_obj(data_of(j), "episode"), *mappers = js_arr(ep, "mappers"), *m;
  const cJSON *pick = NULL;
  cJSON_ArrayForEach(m, mappers) {
    char *s = cJSON_PrintUnformatted(m);
    int wv = s && has_widevine(s), hd = s && strstr(s, "\"HD\"") != NULL;
    free(s);
    if (wv && (!pick || hd)) pick = m;
    if (wv && hd) break;
  }
  const char *err = NULL;
  if (st == 401) forget(); /* (the session ended: the caller asks to sign in) */
  if (!pick) err = st == 401 || st == 403 ? "Sign in to watch" : st == 402 ? "This needs a Cavea subscription"
                 : st == 200 ? "No stream this TV can play" : st == 0 ? "No connection to cavea.plus" : "The episode could not be opened";
  if (pick) {
    const char *id = js_str(pick, "id", "");
    snprintf(srcManifest, sizeof srcManifest, CAVEA_API "/stream/%s/", id);
    snprintf(srcLicense, sizeof srcLicense, CAVEA_API "/wv-proxy/%s", id);
    size_t n = 0; srcHeaders[0] = 0;
    if (jar[0]) add_hdr(&n, "Cookie", jar);
    add_hdr(&n, "User-Agent", CAVEA_UA);
    add_hdr(&n, "Origin", CAVEA_SITE);
    add_hdr(&n, "Referer", CAVEA_SITE "/");
    CvWatch w; memset(&w, 0, sizeof w);
    snprintf(w.session, sizeof w.session, "%s", js_str(data_of(j), "watchSessionId", ""));
    snprintf(w.episodeId, sizeof w.episodeId, "%s", js_str(ep, "id", ""));
    snprintf(w.movieId, sizeof w.movieId, "%s", js_str(ep, "movieId", ""));
    w.creditsStart = js_numstr(ep, "creditsStart", 0);
    w.introStart = js_numstr(ep, "introStart", 0); w.introEnd = js_numstr(ep, "introEnd", 0);
    const cJSON *h = js_obj(ep, "watchHistory");
    if (h) {
      w.at = js_numstr(h, "currentTime", 0); w.progress = js_numstr(h, "progress", 0);
      snprintf(w.language, sizeof w.language, "%s", js_str(h, "language", ""));
      snprintf(w.caption, sizeof w.caption, "%s", js_str(h, "caption", ""));
    }
    VidSource s = { .manifest = srcManifest, .license = srcLicense, .headers = srcHeaders, .start = cavea_resume_at(w.at, w.progress, w.creditsStart) };
    r->cb(&s, &w, NULL, r->ud);
  } else {
    fprintf(stderr, "[cavea] episode stream: HTTP %d, %d mappers\n", st, cJSON_GetArraySize(mappers));
    r->cb(NULL, NULL, err, r->ud);
  }
  net_json_free(j); free(r);
}
void cavea_episode_stream(const char *episodeId, void (*cb)(const VidSource *, const CvWatch *, const char *, void *), void *ud) {
  StreamReq *r = calloc(1, sizeof *r); r->cb = cb; r->ud = ud;
  char url[512], h[4400];
  snprintf(url, sizeof url, CAVEA_API "/episodes/%s?lang=%s&profileId=%s", episodeId, lang(), profileId);
  api_headers(h, sizeof h);
  net_get_hdr(url, h, stream_done, r);
}

/* ---- progress, the way the website keeps it ---- */
#define FINISHED_MARGIN 6.0 /* seconds left that count as finished */
double cavea_resume_at(double at, double progress, double creditsStart) {
  if (progress >= 1 || at <= 0) return 0;
  if (creditsStart > 0 && at >= creditsStart) return 0;
  if (progress > 0 && at / progress - at <= FINISHED_MARGIN) return 0;
  return at;
}
int cavea_finished(const CvEpisode *e) { return e->at > 0 && cavea_resume_at(e->at, e->progress, e->creditsStart) == 0; }
int cavea_resume_episode(const CvEpisode *eps, int n) {
  int last = -1;
  for (int i = 0; i < n; i++)
    if (eps[i].updated[0] && (last < 0 || strcmp(eps[i].updated, eps[last].updated) > 0)) last = i; /* ISO 8601 sorts */
  if (last < 0) return 0;
  if (cavea_finished(&eps[last]) && last + 1 < n && !eps[last + 1].soon) return last + 1;
  return last;
}
static void progress_done(int st, const unsigned char *body, size_t len, void *ud) {
  (void)body; (void)len; (void)ud;
  if (st != 200 && st != 201) fprintf(stderr, "[cavea] progress: HTTP %d\n", st);
}
void cavea_progress(const CvWatch *w, double at, double dur, const char *const *spans, int nspans, int now) {
#ifdef SB_MAC
  return; /* the preview's stand-in plays nothing: never into the account's history */
#endif
  if (!jar[0] || !w || !w->episodeId[0] || !(dur > 0)) return;
  double cap = dur - 5, t = at < cap ? at : cap; /* (the website never stores the last 5 s) */
  double progress = t > 0 ? t / dur : w->progress;
  if (t <= 0) t = w->at;
  cJSON *o = cJSON_CreateObject();
  cJSON_AddStringToObject(o, "watchSessionId", w->session);
  cJSON *a = cJSON_AddArrayToObject(o, "playedSegments");
  for (int i = 0; i < nspans; i++) cJSON_AddItemToArray(a, cJSON_CreateString(spans[i]));
  cJSON_AddNumberToObject(o, "currentTime", t);
  cJSON_AddStringToObject(o, "episodeId", w->episodeId);
  cJSON_AddStringToObject(o, "movieId", w->movieId);
  cJSON_AddStringToObject(o, "profileId", profileId);
  cJSON_AddStringToObject(o, "language", w->language);
  cJSON_AddStringToObject(o, "caption", w->caption);
  cJSON_AddNumberToObject(o, "progress", progress);
  cJSON_AddStringToObject(o, "quality", "HD");
  cJSON_AddStringToObject(o, "origin", "web");
  char *body = cJSON_PrintUnformatted(o);
  cJSON_Delete(o);
  if (!body) return;
  if (now) {
    char cookie[4200]; snprintf(cookie, sizeof cookie, "Cookie: %s", jar);
    const char *hs[] = { "Origin: " CAVEA_SITE, "Referer: " CAVEA_SITE "/", "app-origin: tizen", "Accept: application/json",
                         "Content-Type: application/json", cookie, NULL };
    int st = net_post_sync(CAVEA_API "/progress", hs, body, strlen(body), 3000);
    if (st != 200 && st != 201) fprintf(stderr, "[cavea] progress: HTTP %d\n", st);
  } else {
    char h[4500]; api_headers(h, sizeof h);
    size_t hl = strlen(h); snprintf(h + hl, sizeof h - hl, "\nContent-Type: application/json");
    net_send("POST", CAVEA_API "/progress", h, body, strlen(body), 20000, progress_done, NULL);
  }
  free(body);
}
