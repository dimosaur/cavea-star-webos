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
static char jar[4096], profileId[48], userName[192];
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
/* what is begun, from Continue Watching and what was played since: a film's page comes without its progress (a
   series' episodes have theirs) */
static struct { char episode[40], history[40]; double at; float progress; } begun[64]; static int nbegun;
static unsigned profSerial, account; static int nprofs, subscribed = -1; static char userEmail[128];
static void forget(void) {
  jar[0] = profileId[0] = userName[0] = userEmail[0] = 0; nbegun = nprofs = 0; subscribed = -1; profSerial++; account++;
  store_remove("session"); store_remove("profileId"); store_remove("saved");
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
typedef struct { CvDone cb; void *ud; unsigned who; } Pending;

void cavea_pump(void) {
  if (!loginMu) return;
  SDL_LockMutex(loginMu); Login *l = loginDone; loginDone = NULL; SDL_UnlockMutex(loginMu);
  if (!l) return;
  if (l->jar[0] && l->status == 200) {
    snprintf(jar, sizeof jar, "%s", l->jar); store_set("session", jar); store_flush(); account++;
    cavea_fetch_user(l->cb, l->ud); /* the profile next, then the caller hears */
  } else if (l->cb) l->cb(0, l->err, l->ud);
  if (l->json) { wipe(l->json, l->jsonCap); free(l->json); } /* (the password) */
  free(l);
}

/* ---- the profile ---- */
static CvProfile profs[CV_MAX_PROFILES];
const char *cavea_user_email(void) { return cavea_signed_in() ? userEmail : ""; }
/* removed from the history once, an episode keeps that entry for good: Cavea answers 200 to what is saved, and shows none of it */
static char untracked[40];
static void use_profile(const char *id) {
  if (strcmp(profileId, id)) { profSerial++; nbegun = 0; untracked[0] = 0; }
  snprintf(profileId, sizeof profileId, "%s", id); store_set("profileId", profileId);
  userName[0] = 0;
  for (int i = 0; i < nprofs; i++) if (!strcmp(profs[i].id, profileId)) snprintf(userName, sizeof userName, "%s", profs[i].name);
}
typedef struct { Pending p; char id[48]; } Choose;
static void chosen_done(int st, const unsigned char *body, size_t len, void *ud) {
  (void)body; (void)len;
  Choose *c = ud;
  int ok = st >= 200 && st < 300;
  if (c->p.who != account) ok = 0; else if (ok) use_profile(c->id);
  fprintf(stderr, "[cavea] profile chosen: HTTP %d\n", st);
  if (c->p.cb) c->p.cb(ok, ok ? NULL : c->p.who != account ? "Signed out" : st == 0 ? "No connection to cavea.plus" : "cavea.plus did not take the profile", c->p.ud);
  free(c);
}
/* the profile in use for this session, as the website's profile page does: the answer's calls (progress, Continue
   Watching) are that profile's */
static void choose(const char *id, CvDone cb, void *ud) {
  Choose *c = calloc(1, sizeof *c); c->p.cb = cb; c->p.ud = ud; c->p.who = account; snprintf(c->id, sizeof c->id, "%s", id);
  char url[160], h[4500]; snprintf(url, sizeof url, CAVEA_API "/profiles/%s/chosen", id);
  api_headers(h, sizeof h);
  size_t hl = strlen(h); snprintf(h + hl, sizeof h - hl, "\nContent-Type: application/json");
  net_send("PUT", url, h, "{}", 2, 20000, chosen_done, c);
}
void cavea_avatar_url(const char *a, char *out, size_t cap) {
  out[0] = 0;
  if (!strncmp(a, "avatar", 6) && !a[strspn(a, "avtr-0123456789")]) snprintf(out, cap, CAVEA_SITE "/assets/images/avatars/%s.svg", a);
  else if (*a) cavea_image_url(a, out, cap);
}
static void user_done(int st, const unsigned char *body, size_t len, void *ud) {
  Pending *p = ud;
  cJSON *j = st == 200 ? net_json(body) : NULL;
  const cJSON *d = data_of(j), *user = js_obj(d, "user");
  int mine = p->who == account, ok = mine && user && *js_str(user, "id", ""); /* (not signed out since) */
  const char *err = NULL;
  if (ok) {
    const char *pid = js_str(d, "chosenProfileId", "");
    if (!*pid) { const cJSON *pr = js_obj(d, "profile"); pid = js_str(pr, "id", ""); }
    const cJSON *e; nprofs = 0;
    cJSON_ArrayForEach(e, js_arr(d, "profiles")) {
      if (nprofs == CV_MAX_PROFILES) break;
      snprintf(profs[nprofs].id, sizeof profs[nprofs].id, "%s", js_str(e, "id", ""));
      snprintf(profs[nprofs].name, sizeof profs[nprofs].name, "%s", js_str(e, "name", ""));
      snprintf(profs[nprofs].key, sizeof profs[nprofs].key, "%s", js_str(e, "avatar", ""));
      cavea_avatar_url(profs[nprofs].key, profs[nprofs].avatar, sizeof profs[nprofs].avatar);
      profs[nprofs].kids = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(e, "forKids"));
      if (profs[nprofs].id[0]) nprofs++;
    }
    snprintf(userEmail, sizeof userEmail, "%s", js_str(user, "email", ""));
    use_profile(pid);
    cavea_plan(NULL, NULL);
    if (!userName[0]) snprintf(userName, sizeof userName, "%s", js_str(user, "firstName", js_str(user, "name", "")));
    fprintf(stderr, "[cavea] signed in, %d profiles, one %s\n", nprofs, profileId[0] ? "chosen" : "not chosen");
    if (!profileId[0] && nprofs) { /* none chosen yet: the first (the account's own), then the caller hears */
      choose(profs[0].id, p->cb, p->ud);
      net_json_free(j); free(p); return;
    }
  } else if (!mine || st == 401) { if (mine) forget(); err = "Signed out"; }
  else err = st == 0 ? "No connection to cavea.plus" : "cavea.plus did not tell who is signed in";
  if (p->cb) p->cb(ok, err, p->ud);
  net_json_free(j); free(p);
}
const CvProfile *cavea_profiles(int *n) { *n = cavea_signed_in() ? nprofs : 0; return profs; }
const char *cavea_profile_id(void) { return profileId; }
void cavea_need_user(void) { if (cavea_signed_in() && !nprofs) cavea_fetch_user(NULL, NULL); }
unsigned cavea_profile_serial(void) { return profSerial; }
unsigned cavea_account_serial(void) { return account; }
void cavea_choose_profile(const char *id, CvDone cb, void *ud) { choose(id, cb, ud); }
typedef struct { Pending p; const char *err; } ProfReq;
static void prof_done(int st, const unsigned char *body, size_t len, void *ud) {
  (void)body; (void)len;
  ProfReq *r = ud;
  fprintf(stderr, "[cavea] profiles changed: HTTP %d\n", st);
  if (r->p.who != account) { if (r->p.cb) r->p.cb(0, "Signed out", r->p.ud); }
  else if (st >= 200 && st < 300) cavea_fetch_user(r->p.cb, r->p.ud); /* the list as it is now, then the caller hears */
  else if (r->p.cb) r->p.cb(0, st == 0 ? "No connection to cavea.plus" : r->err, r->p.ud);
  free(r);
}
static void prof_send(const char *method, const char *url, cJSON *o /* taken over; NULL none */, const char *err, CvDone cb, void *ud) {
  ProfReq *r = calloc(1, sizeof *r); r->p.cb = cb; r->p.ud = ud; r->p.who = account; r->err = err;
  char *b = o ? cJSON_PrintUnformatted(o) : NULL, h[4500]; cJSON_Delete(o);
  api_headers(h, sizeof h);
  size_t hl = strlen(h); if (b) snprintf(h + hl, sizeof h - hl, "\nContent-Type: application/json");
  net_send(method, url, h, b ? b : "", b ? strlen(b) : 0, 20000, prof_done, r);
  free(b);
}
static cJSON *prof_json(const char *name, int kids, const char *avatar) {
  cJSON *o = cJSON_CreateObject(); cJSON_AddStringToObject(o, "name", name); cJSON_AddBoolToObject(o, "forKids", kids); cJSON_AddStringToObject(o, "avatar", avatar);
  return o;
}
void cavea_add_profile(const char *name, int avatar, CvDone cb, void *ud) {
  char av[16]; snprintf(av, sizeof av, "avatar-%d", avatar);
  prof_send("POST", CAVEA_API "/profiles", prof_json(name, 0 /* (it filters nothing there: not offered) */, av), "cavea.plus did not add the profile", cb, ud);
}
void cavea_edit_profile(const char *id, const char *name, int avatar, CvDone cb, void *ud) {
  const CvProfile *p = NULL; for (int i = 0; i < nprofs; i++) if (!strcmp(profs[i].id, id)) p = &profs[i];
  if (!p) { if (cb) cb(0, "cavea.plus did not save the profile", ud); return; }
  char av[16], url[160]; snprintf(av, sizeof av, "avatar-%d", avatar); snprintf(url, sizeof url, CAVEA_API "/profiles/%s", id);
  prof_send("PUT", url, prof_json(name, p->kids, avatar ? av : p->key), "cavea.plus did not save the profile", cb, ud);
}
void cavea_delete_profile(const char *id, CvDone cb, void *ud) {
  char url[160]; snprintf(url, sizeof url, CAVEA_API "/profiles?id=%s", id);
  prof_send("DELETE", url, NULL, "cavea.plus did not delete the profile", cb, ud);
}
void cavea_fetch_user(CvDone cb, void *ud) {
  Pending *p = calloc(1, sizeof *p); p->cb = cb; p->ud = ud; p->who = account;
  char h[4500]; api_headers(h, sizeof h);
  size_t hl = strlen(h); snprintf(h + hl, sizeof h - hl, "\nContent-Type: application/json");
  net_send("POST", CAVEA_API "/auth/fetch", h, "{}", 2, 20000, user_done, p);
}

typedef struct { void (*cb)(const CvPlan *, void *); void *ud; unsigned who; } PlanReq;
static void plan_done(int st, const unsigned char *body, size_t len, void *ud) {
  (void)len;
  PlanReq *r = ud; cJSON *j = st == 200 ? net_json(body) : NULL; const cJSON *p = js_obj(data_of(j), "plan"); CvPlan o = { 0 };
  if (p) {
    snprintf(o.name, sizeof o.name, "%s", js_str(p, "name", "")); snprintf(o.quality, sizeof o.quality, "%s", js_str(p, "qualityLimit", ""));
    o.devices = (int)js_num(p, "deviceLimit", 0); o.profiles = (int)js_num(p, "profileLimit", 0); o.adFree = cJSON_IsTrue(cJSON_GetObjectItem(p, "adFree"));
    const char *slug = js_str(p, "slug", "");
    if (r->who == account) subscribed = *slug ? strcmp(slug, "free") != 0 : -1;
  } else fprintf(stderr, "[cavea] plan: HTTP %d\n", st);
  if (r->cb) r->cb(p ? &o : NULL, r->ud);
  net_json_free(j); free(r);
}
void cavea_plan(void (*cb)(const CvPlan *, void *), void *ud) {
  PlanReq *r = calloc(1, sizeof *r); r->cb = cb; r->ud = ud; r->who = account;
  char url[160], h[4500]; snprintf(url, sizeof url, CAVEA_API "/subscriptions/subscription/plan?lang=%s", lang());
  api_headers(h, sizeof h); net_get_hdr(url, h, plan_done, r);
}
int cavea_subscribed(void) { return cavea_signed_in() ? subscribed : -1; }
CvLock cavea_lock(const CvEpisode *e) {
  if (e->bought || !cavea_signed_in()) return CV_OPEN;
  if (!strcmp(e->access, "EST")) return CV_BUY;
  return !strcmp(e->access, "SVOD") && !subscribed ? CV_SUBSCRIBE : CV_OPEN;
}
typedef struct { void (*cb)(CvSession *, int, void *); void *ud; } SessReq;
static int sess_cmp(const void *a, const void *b) {
  const CvSession *x = a, *y = b;
  return x->current != y->current ? y->current - x->current : (y->last > x->last) - (y->last < x->last);
}
static void sess_done(int st, const unsigned char *body, size_t len, void *ud) {
  (void)len;
  SessReq *r = ud; cJSON *j = st == 200 ? net_json(body) : NULL; const cJSON *a = js_arr(data_of(j), "userSessions"), *e;
  int n = 0; CvSession *v = a ? calloc(cJSON_GetArraySize(a) + 1, sizeof *v) : NULL;
  if (v) cJSON_ArrayForEach(e, a) {
    CvSession *s = &v[n]; struct tm t = { 0 };
    snprintf(s->id, sizeof s->id, "%s", js_str(e, "id", "")); if (!s->id[0]) continue;
    snprintf(s->agent, sizeof s->agent, "%s", js_str(e, "agent", "")); snprintf(s->profile, sizeof s->profile, "%s", js_str(e, "profileName", ""));
    if (sscanf(js_str(e, "lastLogin", ""), "%d-%d-%dT%d:%d:%d", &t.tm_year, &t.tm_mon, &t.tm_mday, &t.tm_hour, &t.tm_min, &t.tm_sec) == 6) { t.tm_year -= 1900; t.tm_mon--; s->last = (long long)timegm(&t); }
    s->current = cJSON_IsTrue(cJSON_GetObjectItem(e, "current")); n++;
  } else fprintf(stderr, "[cavea] sessions: HTTP %d\n", st);
  if (v) qsort(v, (size_t)n, sizeof *v, sess_cmp);
  r->cb(v, n, r->ud);
  net_json_free(j); free(r);
}
void cavea_sessions(void (*cb)(CvSession *, int, void *), void *ud) {
  SessReq *r = calloc(1, sizeof *r); r->cb = cb; r->ud = ud;
  char h[4500]; api_headers(h, sizeof h); net_get_hdr(CAVEA_API "/auth/sessions", h, sess_done, r);
}
static void sess_ended(int st, const unsigned char *body, size_t len, void *ud) {
  (void)body; (void)len;
  Pending *p = ud; int ok = st >= 200 && st < 300;
  fprintf(stderr, "[cavea] session ended: HTTP %d\n", st);
  if (p->cb) p->cb(ok, ok ? NULL : st == 0 ? "No connection to cavea.plus" : "cavea.plus did not sign it out", p->ud);
  free(p);
}
void cavea_session_end(const char *id, CvDone cb, void *ud) {
  Pending *p = calloc(1, sizeof *p); p->cb = cb; p->ud = ud;
  cJSON *o = cJSON_CreateObject(); if (id) cJSON_AddStringToObject(o, "id", id);
  char *b = cJSON_PrintUnformatted(o), h[4500]; cJSON_Delete(o);
  api_headers(h, sizeof h);
  size_t hl = strlen(h); snprintf(h + hl, sizeof h - hl, "\nContent-Type: application/json");
  net_send("POST", id ? CAVEA_API "/auth/session-remove" : CAVEA_API "/auth/sessions/remove-others", h, b, strlen(b), 20000, sess_ended, p);
  free(b);
}

/* ---- the catalog ---- */
int cavea_fmt_length(char *b, size_t cap, int m) {
  if (m < 60) return snprintf(b, cap, tr("%d min"), m);
  return m % 60 ? snprintf(b, cap, tr("%d h %d min"), m / 60, m % 60) : snprintf(b, cap, tr("%d h"), m / 60);
}
static void one_line(char *s) { /* its paragraphs as one: it is shown on a few lines */
  char *o = s; int gap = 0;
  for (; *s; s++) {
    if (*s == '\n' || *s == '\r' || *s == ' ') { gap = 1; continue; }
    char c = *s;
    if (gap) *o++ = ' '; /* (never past s: the gap was one letter at least) */
    gap = 0; *o++ = c;
  }
  *o = 0;
}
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
  one_line(t->desc);
  t->year = (int)js_num(m, "year", 0);
  snprintf(t->access, sizeof t->access, "%s", js_str(m, "type", ""));
  t->bought = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(m, "bought"));
  t->listed = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(m, "inPlaylist"));
  t->imdb = (float)js_numstr(m, "imdb", 0);
  double secs = js_numstr(m, "duration", 0); /* (a title's is in seconds; its episodes' are in anything) */
  t->minutes = secs >= 60 && secs < 10 * 3600 ? (int)(secs / 60 + 0.5) : 0;
}

static void fill_history(CvEpisode *x, const cJSON *h) {
  if (!h) return;
  x->at = js_numstr(h, "currentTime", 0);
  x->progress = (float)js_numstr(h, "progress", 0);
  snprintf(x->updated, sizeof x->updated, "%s", js_str(h, "updatedAt", ""));
}

/* a row may hold pictures beside its titles (a person, a theme), each leading to another list: one that leads to a
   single title becomes a card of that title */
#define MAX_TARGETS 8
typedef struct { void (*cb)(CvHome *, void *); void *ud; CvHome *h; char target[MAX_TARGETS][96]; int n, at; } HomeReq;
static void home_next(HomeReq *r);
static void target_done(int st, const unsigned char *body, size_t len, void *ud) {
  (void)len;
  HomeReq *r = ud;
  cJSON *j = st == 200 ? net_json(body) : NULL;
  const cJSON *items = js_arr(data_of(j), "items");
  if (cJSON_GetArraySize(items) == 1)
    for (int i = 0; i < r->h->n; i++) for (int k = 0; k < r->h->rows[i].n; k++) {
      CvTitle *t = &r->h->rows[i].items[k];
      if (strcmp(t->target, r->target[r->at])) continue;
      char poster[sizeof t->poster]; memcpy(poster, t->poster, sizeof poster);
      fill_title(t, cJSON_GetArrayItem(items, 0));
      memcpy(t->poster, poster, sizeof poster); t->card = 1; t->target[0] = 0;
    }
  if (st != 200) fprintf(stderr, "[cavea] card's list: HTTP %d\n", st);
  net_json_free(j); r->at++; home_next(r);
}
static void home_next(HomeReq *r) {
  if (r->at < r->n) {
    char url[512], hd[4400], *es = curl_easy_escape(NULL, r->target[r->at], 0);
    snprintf(url, sizeof url, CAVEA_API "/blocks/%s?lang=%s", es ? es : "", lang()); curl_free(es);
    api_headers(hd, sizeof hd);
    net_get_hdr(url, hd, target_done, r);
    return;
  }
  CvHome *h = r->h; int rows = 0;
  for (int i = 0; i < h->n; i++) { /* without the cards that lead to nothing the app can open */
    CvRow *row = &h->rows[i]; int n = 0;
    for (int k = 0; k < row->n; k++) if (!row->items[k].target[0]) { if (n != k) row->items[n] = row->items[k]; n++; }
    row->n = n;
    if (n) h->rows[rows++] = *row; else free(row->items);
  }
  h->n = rows;
  r->cb(h, r->ud); free(r);
}
static void home_done(int st, const unsigned char *body, size_t len, void *ud) {
  (void)len;
  HomeReq *r = ud;
  cJSON *j = st == 200 ? net_json(body) : NULL;
  const cJSON *items = js_arr(data_of(j), "items"), *b;
  if (!items) {
    fprintf(stderr, "[cavea] home: HTTP %d\n", st);
    r->cb(NULL, r->ud); net_json_free(j); free(r); return;
  }
  CvHome *h = r->h = calloc(1, sizeof *h);
  h->rows = calloc(cJSON_GetArraySize(items) + 1, sizeof *h->rows);
  cJSON_ArrayForEach(b, items) {
    const cJSON *movies = js_arr(b, "movies"), *cards = js_arr(b, "blockItems"), *m;
    CvRow *row = &h->rows[h->n++];
    snprintf(row->title, sizeof row->title, "%s", js_str(b, "title", ""));
    snprintf(row->slug, sizeof row->slug, "%s", js_str(b, "slug", ""));
    row->items = calloc(cJSON_GetArraySize(movies) + cJSON_GetArraySize(cards) + 1, sizeof *row->items);
    const cJSON *next = cards ? cards->child : NULL;
    m = movies ? movies->child : NULL;
    while (m || next) { /* both in the order of their places */
      if (next && (!m || js_num(next, "position", 0) <= js_num(m, "position", 0))) {
        const char *image = js_str(next, "image", ""), *to = js_str(next, "targetSlug", ""); int i = 0;
        while (i < r->n && strcmp(r->target[i], to)) i++;
        if (*image && *to && i < MAX_TARGETS && strlen(to) < sizeof r->target[0] && !strcmp(js_str(next, "type", ""), "block")) {
          if (i == r->n) strcpy(r->target[r->n++], to);
          CvTitle *t = &row->items[row->n++];
          strcpy(t->target, to); cavea_image_url(image, t->poster, sizeof t->poster);
        }
        next = next->next;
      } else { fill_title(&row->items[row->n++], m); m = m->next; }
    }
  }
  net_json_free(j);
  home_next(r);
}
void cavea_home(void (*cb)(CvHome *, void *), void *ud) {
  HomeReq *r = calloc(1, sizeof *r); r->cb = cb; r->ud = ud;
  char url[256], h[4400]; snprintf(url, sizeof url, CAVEA_API "/blocks?lang=%s&supportsCollections=true&limit=20", lang());
  api_headers(h, sizeof h);
  net_get_hdr(url, h, home_done, r);
}
static void begun_set(const char *episode, const char *history, double at, float progress) {
  int i = 0; while (i < nbegun && strcmp(begun[i].episode, episode)) i++;
  if (i == nbegun) { if (nbegun == 64 || !*episode) return; nbegun++; snprintf(begun[i].episode, sizeof begun[i].episode, "%s", episode); begun[i].history[0] = 0; }
  if (*history) snprintf(begun[i].history, sizeof begun[i].history, "%s", history);
  begun[i].at = at; begun[i].progress = progress;
}
typedef struct { void (*cb)(CvRow *, void *); void *ud; unsigned who; } ContReq;
static void cont_done(int st, const unsigned char *body, size_t len, void *ud) {
  ContReq *r = ud;
  if (r->who != profSerial) { r->cb(NULL, r->ud); free(r); return; } /* (another profile's by now) */
  cJSON *j = st == 200 ? net_json(body) : NULL;
  const cJSON *list = cJSON_IsArray(j) ? j : data_of(j), *e;
  if (list && !cJSON_IsArray(list)) { const cJSON *a = js_arr(list, "rows"); list = a ? a : js_arr(list, "items"); }
  CvRow *row = NULL;
  if (list && cJSON_IsArray(list)) {
    row = calloc(1, sizeof *row);
    row->cont = 1; nbegun = 0;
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
      t->at = (float)js_numstr(js_obj(e, "watchHistory"), "currentTime", 0);
      begun_set(js_str(js_obj(e, "watchHistory"), "episodeId", ""), t->historyId, t->at, t->progress);
    }
  } else fprintf(stderr, "[cavea] continue watching: HTTP %d\n", st);
  r->cb(row, r->ud);
  net_json_free(j); free(r);
}
void cavea_continue(void (*cb)(CvRow *, void *), void *ud) {
  ContReq *r = calloc(1, sizeof *r); r->cb = cb; r->ud = ud; r->who = profSerial;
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
  for (int i = 0; i < nbegun; i++) if (!strcmp(begun[i].history, historyId)) begun[i--] = begun[--nbegun];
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

/* ---- the watchlist ---- */
int cavea_watchlist_any(void) { return cavea_signed_in() && profileId[0] && !strcmp(store_get("saved", ""), profileId); }
static void watch_note(int any) { if (any == cavea_watchlist_any()) return; if (any) store_set("saved", profileId); else store_remove("saved"); }
static void watch_checked(int st, const unsigned char *body, size_t len, void *ud) {
  (void)len;
  Pending *p = ud; int mine = p->who == profSerial;
  cJSON *j = st == 200 && mine ? net_json(body) : NULL;
  const cJSON *d = data_of(j), *items = cJSON_IsArray(d) ? d : js_arr(d, "items");
  if (items) watch_note(cJSON_GetArraySize(items) > 0);
  else { fprintf(stderr, "[cavea] watchlist: HTTP %d\n", st); if (st == 401 && mine) forget(); }
  if (p->cb) p->cb(items != NULL, NULL, p->ud);
  net_json_free(j); free(p);
}
void cavea_watchlist_check(CvDone cb, void *ud) {
  Pending *p = calloc(1, sizeof *p); p->cb = cb; p->ud = ud; p->who = profSerial;
  char url[256], h[4500]; snprintf(url, sizeof url, CAVEA_API "/playlists/default?id=%s&lang=%s&offset=0&limit=1", profileId, lang());
  api_headers(h, sizeof h); net_get_hdr(url, h, watch_checked, p);
}
typedef struct { void (*cb)(CvTitle *, int, void *); void *ud; unsigned who; CvTitle *v; int n, got; } WatchReq;
static void watch_next(WatchReq *r);
static void watch_page(int st, const unsigned char *body, size_t len, void *ud) {
  (void)len;
  WatchReq *r = ud; int mine = r->who == profSerial;
  cJSON *j = st == 200 && mine ? net_json(body) : NULL;
  const cJSON *d = data_of(j), *items = cJSON_IsArray(d) ? d : js_arr(d, "items"), *e;
  int n = cJSON_GetArraySize(items), total = (int)js_num(d, "count", 0);
  if (!items) {
    fprintf(stderr, "[cavea] watchlist: HTTP %d\n", st);
    if (st == 401 && mine) forget();
    free(r->v); r->cb(NULL, 0, r->ud); net_json_free(j); free(r); return;
  }
  r->v = realloc(r->v, sizeof *r->v * (size_t)(r->n + n + 1));
  cJSON_ArrayForEach(e, items) {
    const cJSON *m = js_obj(e, "movie");
    fill_title(&r->v[r->n], m ? m : e);
    if (r->v[r->n].slug[0]) r->n++;
  }
  net_json_free(j); r->got += n;
  if (n && r->got < total) { watch_next(r); return; }
  watch_note(r->n > 0);
  r->cb(r->v, r->n, r->ud); free(r);
}
static void watch_next(WatchReq *r) {
  char url[256], h[4500]; snprintf(url, sizeof url, CAVEA_API "/playlists/default?id=%s&lang=%s&offset=%d&limit=100", profileId, lang(), r->got);
  api_headers(h, sizeof h); net_get_hdr(url, h, watch_page, r);
}
void cavea_watchlist(void (*cb)(CvTitle *, int, void *), void *ud) {
  WatchReq *r = calloc(1, sizeof *r); r->cb = cb; r->ud = ud; r->who = profSerial;
  watch_next(r);
}
/* cavea.plus has one call, which turns a title's place on the list over and says which way ("removed"): turned the
   wrong way (the list changed on another device), it is turned back once */
typedef struct { void (*cb)(int, int, const char *, void *); void *ud; unsigned who; int want, again; char id[40]; } WatchSet;
static void watch_turn(WatchSet *r);
static void watch_turned(int st, const unsigned char *body, size_t len, void *ud) {
  WatchSet *r = ud; int mine = r->who == profSerial, ok = mine && st >= 200 && st < 300, on = ok && !(len < 40 && body && strstr((const char *)body, "removed"));
  fprintf(stderr, "[cavea] watchlist changed: HTTP %d\n", st);
  if (ok && on != r->want && !r->again) { r->again = 1; watch_turn(r); return; }
  if (st == 401 && mine) forget();
  if (ok && on) watch_note(1); else if (ok) cavea_watchlist_check(NULL, NULL); /* (it may have been the last) */
  r->cb(ok, on, ok ? NULL : st == 401 || !mine ? "Signed out" : st == 0 ? "No connection to cavea.plus" : "cavea.plus did not change the watchlist", r->ud);
  free(r);
}
static void watch_turn(WatchSet *r) {
  cJSON *o = cJSON_CreateObject(); cJSON_AddStringToObject(o, "profileId", profileId); cJSON_AddStringToObject(o, "movieId", r->id);
  char *b = cJSON_PrintUnformatted(o), h[4500]; cJSON_Delete(o);
  api_headers(h, sizeof h);
  size_t hl = strlen(h); snprintf(h + hl, sizeof h - hl, "\nContent-Type: application/json");
  net_send("POST", CAVEA_API "/playlists/item", h, b, strlen(b), 20000, watch_turned, r);
  free(b);
}
void cavea_watchlist_set(const char *titleId, int on, void (*cb)(int, int, const char *, void *), void *ud) {
  WatchSet *r = calloc(1, sizeof *r); r->cb = cb; r->ud = ud; r->who = profSerial; r->want = on; snprintf(r->id, sizeof r->id, "%s", titleId);
  watch_turn(r);
}

/* ---- the Films and Series lists ---- */
typedef struct { void (*cb)(CvTitle *, int, int, void *); void *ud; unsigned who; } ListReq;
static void list_done(int st, const unsigned char *body, size_t len, void *ud) {
  (void)len;
  ListReq *r = ud;
  cJSON *j = st == 200 ? net_json(body) : NULL;
  const cJSON *d = data_of(j), *items = js_arr(d, "items"), *m;
  CvTitle *out = NULL; int n = 0;
  if (items) {
    out = calloc(cJSON_GetArraySize(items) + 1, sizeof *out);
    cJSON_ArrayForEach(m, items) fill_title(&out[n++], m);
  } else fprintf(stderr, "[cavea] list: HTTP %d\n", st);
  if (st == 401 && r->who == account) forget(); /* (the session ended: the page asks to sign in) */
  r->cb(out, n, (int)js_num(d, "count", n), r->ud);
  net_json_free(j); free(r);
}
/* the website's own search: in either language's words, the best first */
void cavea_search(const char *words, void (*cb)(CvTitle *, int, int, void *), void *ud) {
  ListReq *r = calloc(1, sizeof *r); r->cb = cb; r->ud = ud; r->who = account;
  cJSON *o = cJSON_CreateObject(); cJSON_AddStringToObject(o, "q", words); cJSON_AddStringToObject(o, "lang", lang());
  char *body = cJSON_PrintUnformatted(o), h[4500]; cJSON_Delete(o);
  api_headers(h, sizeof h);
  size_t hl = strlen(h); snprintf(h + hl, sizeof h - hl, "\nContent-Type: application/json");
  net_send("POST", CAVEA_API "/search/movies", h, body, strlen(body), 20000, list_done, r);
  free(body);
}
static void list_get(const CvQuery *q, NetCb cb, void *ud) {
  char url[512], h[4500];
  int n = snprintf(url, sizeof url, CAVEA_API "/movies/list?lang=%s&movieType=%s&order=%s&offset=%d&limit=%d", lang(), q->type, q->order, q->offset, q->limit);
  const char *const K[] = { "genre", "country", "dub", "types" }, *const V[] = { q->genre, q->country, q->dub, q->access };
  for (int i = 0; i < 4; i++) if (V[i] && *V[i] && n < (int)sizeof url) n += snprintf(url + n, sizeof url - n, "&%s=%s", K[i], V[i]);
  if (q->scored && n < (int)sizeof url) snprintf(url + n, sizeof url - n, "&imdb=0,10"); /* (a range leaves out the ones without a score) */
  api_headers(h, sizeof h);
  net_get_hdr(url, h, cb, ud);
}
void cavea_list(const CvQuery *q, void (*cb)(CvTitle *, int, int, void *), void *ud) {
  ListReq *r = calloc(1, sizeof *r); r->cb = cb; r->ud = ud; r->who = account;
  list_get(q, list_done, r);
}

/* cavea.plus's genres, countries and languages are those of the whole catalog: the list is read through once, for what
   its titles have */
typedef struct { char type[16]; CvOptions *o; int step, seen; void (*cb)(CvOptions *, void *); void *ud; } OptReq;
static void opt_next(OptReq *r);
static int opt_cmp(const void *a, const void *b) { return strcmp(((const CvOption *)a)->name, ((const CvOption *)b)->name); }
static void opt_mark(CvOption *o, int n, const char *id) { for (int i = 0; i < n; i++) if (!strcmp(o[i].id, id)) o[i].used = 1; }
static int opt_keep(CvOption *o, int n) { int k = 0; for (int i = 0; i < n; i++) if (o[i].used) o[k++] = o[i]; return k; }
static void opt_finish(OptReq *r, int whole) {
  CvOptions *o = r->o;
  if (!o->ngenres || !o->ncountries || !o->ndubs) { cavea_options_free(o); r->cb(NULL, r->ud); free(r); return; }
  if (whole) { o->ngenres = opt_keep(o->genres, o->ngenres); o->ncountries = opt_keep(o->countries, o->ncountries); o->ndubs = opt_keep(o->dubs, o->ndubs); }
  else o->free = o->subscription = o->buy = 1; /* not read to its end: everything is offered */
  r->cb(o, r->ud); free(r);
}
static void opt_names(int st, const unsigned char *body, size_t len, void *ud) {
  (void)len;
  OptReq *r = ud; CvOptions *o = r->o;
  cJSON *j = st == 200 ? net_json(body) : NULL;
  const cJSON *a = cJSON_IsArray(j) ? j : js_arr(j, "data"), *e;
  CvOption *v = calloc(cJSON_GetArraySize(a) + 1, sizeof *v); int n = 0;
  if (a) cJSON_ArrayForEach(e, a) {
    snprintf(v[n].id, sizeof v[n].id, "%s", js_str(e, r->step == 2 ? "slug" : "id", ""));
    snprintf(v[n].name, sizeof v[n].name, "%s", js_str(e, "name", ""));
    if (v[n].id[0] && v[n].name[0]) n++;
  } else fprintf(stderr, "[cavea] filter %d: HTTP %d\n", r->step, st);
  if (r->step == 0) { qsort(v, n, sizeof *v, opt_cmp); o->genres = v; o->ngenres = n; }
  else if (r->step == 1) { qsort(v, n, sizeof *v, opt_cmp); o->countries = v; o->ncountries = n; }
  else { o->dubs = v; o->ndubs = n; } /* (its order: Georgian first) */
  net_json_free(j); r->step++; opt_next(r);
}
static void opt_titles(int st, const unsigned char *body, size_t len, void *ud) {
  (void)len;
  OptReq *r = ud; CvOptions *o = r->o;
  cJSON *j = st == 200 ? net_json(body) : NULL;
  const cJSON *d = data_of(j), *items = js_arr(d, "items"), *m, *e; int n = 0, total = (int)js_num(d, "count", 0);
  if (items) cJSON_ArrayForEach(m, items) {
    n++;
    cJSON_ArrayForEach(e, js_arr(m, "genres")) opt_mark(o->genres, o->ngenres, js_str(e, "id", ""));
    opt_mark(o->countries, o->ncountries, js_str(js_obj(m, "country"), "id", ""));
    cJSON_ArrayForEach(e, js_arr(m, "languages")) if (cJSON_IsString(e)) opt_mark(o->dubs, o->ndubs, e->valuestring);
    const char *t = js_str(m, "type", "");
    if (!strcmp(t, "AVOD")) o->free = 1; else if (!strcmp(t, "SVOD")) o->subscription = 1; else if (!strcmp(t, "EST")) o->buy = 1;
  }
  net_json_free(j);
  r->seen += n;
  if (!n) opt_finish(r, 0); else if (r->seen >= total) opt_finish(r, 1); else opt_next(r);
}
static void opt_next(OptReq *r) {
  static const char *const PATH[] = { "genres", "countries", "movie-languages/languages" };
  if (r->step > 2) { CvQuery q = { .type = r->type, .order = "newest", .offset = r->seen, .limit = 100 }; list_get(&q, opt_titles, r); return; }
  char url[160], h[4500]; snprintf(url, sizeof url, CAVEA_API "/%s?lang=%s", PATH[r->step], lang());
  api_headers(h, sizeof h);
  net_get_hdr(url, h, opt_names, r);
}
void cavea_options(const char *type, void (*cb)(CvOptions *, void *), void *ud) {
  OptReq *r = calloc(1, sizeof *r); r->o = calloc(1, sizeof *r->o); r->cb = cb; r->ud = ud;
  snprintf(r->type, sizeof r->type, "%s", type);
  opt_next(r);
}
void cavea_options_free(CvOptions *o) { if (o) { free(o->genres); free(o->countries); free(o->dubs); free(o); } }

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
      x->creditsStart = js_numstr(e, "creditsStart", 0);
      x->soon = !strcmp(js_str(e, "status", ""), "CS");
      snprintf(x->access, sizeof x->access, "%s", js_str(e, "type", d->t.access)); x->bought = d->t.bought;
      fill_history(x, js_obj(e, "watchHistory"));
    }
    if (d->neps == 1 && !d->eps[0].updated[0]) for (int i = 0; i < nbegun; i++) if (!strcmp(begun[i].episode, d->eps[0].id)) { d->eps[0].at = begun[i].at; d->eps[0].progress = begun[i].progress; }
    qsort(d->eps, d->neps, sizeof *d->eps, ep_cmp);
    size_t mn = 0;
    if (d->t.year) mn += snprintf(d->meta + mn, sizeof d->meta - mn, "%d", d->t.year);
    if (d->t.minutes && mn < sizeof d->meta) { mn += snprintf(d->meta + mn, sizeof d->meta - mn, "%s", mn ? " · " : ""); if (mn < sizeof d->meta) mn += cavea_fmt_length(d->meta + mn, sizeof d->meta - mn, d->t.minutes); }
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
typedef struct { void (*cb)(const VidSource *, const CvWatch *, const char *, void *); void *ud; unsigned who; } StreamReq;
static char srcManifest[256], srcLicense[256], srcHeaders[16384]; /* (the jar, URL-escaped, can triple) */
static void add_hdr(size_t *n, const char *k, const char *v) {
  char *e = curl_easy_escape(NULL, v, 0);
  if (*n < sizeof srcHeaders) *n += snprintf(srcHeaders + *n, sizeof srcHeaders - *n, "%s%s=%s", *n ? "&" : "", k, e ? e : "");
  curl_free(e);
}
const char *cavea_stream_headers(void) {
  size_t n = 0; srcHeaders[0] = 0;
  if (jar[0]) add_hdr(&n, "Cookie", jar);
  add_hdr(&n, "User-Agent", CAVEA_UA);
  add_hdr(&n, "Origin", CAVEA_SITE);
  add_hdr(&n, "Referer", CAVEA_SITE "/");
  return srcHeaders;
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
  if (st == 401 && r->who == account) forget(); /* (the session ended: the caller asks to sign in) */
  if (!pick) err = st == 401 ? "Sign in to watch" : st == 402 ? CV_NEEDS_PLAN
                 : st == 200 ? "No stream this TV can play" : st == 0 ? "No connection to cavea.plus" : CV_NOT_OPENED;
  if (pick) {
    const char *id = js_str(pick, "id", "");
    snprintf(srcManifest, sizeof srcManifest, CAVEA_API "/stream/%s/", id);
    snprintf(srcLicense, sizeof srcLicense, CAVEA_API "/wv-proxy/%s", id);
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
    VidSource s = { .manifest = srcManifest, .license = srcLicense, .headers = cavea_stream_headers(), .start = cavea_resume_at(w.at, w.progress, w.creditsStart) };
    r->cb(&s, &w, NULL, r->ud);
  } else {
    cJSON *why = st >= 400 ? net_json(body) : NULL; int plan = st == 403 && strstr(js_str(why, "message", ""), "not subscribed");
    fprintf(stderr, "[cavea] episode stream: HTTP %d, %d mappers%s\n", st, cJSON_GetArraySize(mappers), plan ? ", not subscribed" : "");
    if (plan) { err = CV_NEEDS_PLAN; if (r->who == account && subscribed) cavea_plan(NULL, NULL); } /* (it may have ended) */
    net_json_free(why);
    r->cb(NULL, NULL, err, r->ud);
  }
  net_json_free(j); free(r);
}
void cavea_episode_stream(const char *episodeId, void (*cb)(const VidSource *, const CvWatch *, const char *, void *), void *ud) {
  StreamReq *r = calloc(1, sizeof *r); r->cb = cb; r->ud = ud; r->who = account;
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
/* (the length from how far it got: the one cavea.plus sends is in no fixed unit) */
double cavea_left(const CvEpisode *e) { return e->at > 0 && e->progress > 0.001f && e->progress < 1 ? e->at / e->progress - e->at : 0; }
int cavea_resume_episode(const CvEpisode *eps, int n) {
  int last = -1;
  for (int i = 0; i < n; i++)
    if (eps[i].updated[0] && (last < 0 || strcmp(eps[i].updated, eps[last].updated) > 0)) last = i; /* ISO 8601 sorts */
  if (last < 0) return 0;
  if (cavea_finished(&eps[last]) && last + 1 < n && !eps[last + 1].soon) return last + 1;
  return last;
}
int cavea_untracked(const char *episodeId) { return untracked[0] && !strcmp(untracked, episodeId); }
static void progress_done(int st, const unsigned char *body, size_t len, void *ud) {
  (void)len;
  if (st != 200 && st != 201) { fprintf(stderr, "[cavea] progress: HTTP %d\n", st); return; }
  if ((unsigned)(uintptr_t)ud != profSerial) return;
  cJSON *j = net_json(body); const cJSON *d = data_of(j);
  const char *ep = js_str(d, "episodeId", "");
  if (*js_str(d, "deletedAt", "")) {
    if (!cavea_untracked(ep)) fprintf(stderr, "[cavea] progress: the entry was removed, not kept\n");
    snprintf(untracked, sizeof untracked, "%s", ep);
  } else if (cavea_untracked(ep)) untracked[0] = 0;
  net_json_free(j);
}
void cavea_progress(const CvWatch *w, double at, double dur, const char *const *spans, int nspans, int now) {
#ifdef SB_MAC
  return; /* the preview's stand-in plays nothing: never into the account's history */
#endif
  if (!jar[0] || !w || !w->episodeId[0] || !(dur > 0)) return;
  double cap = dur - 5, t = at < cap ? at : cap; /* (the website never stores the last 5 s) */
  double progress = t > 0 ? t / dur : w->progress;
  if (t <= 0) t = w->at;
  begun_set(w->episodeId, "", t, (float)progress);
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
    net_send("POST", CAVEA_API "/progress", h, body, strlen(body), 20000, progress_done, (void *)(uintptr_t)profSerial);
  }
  free(body);
}
