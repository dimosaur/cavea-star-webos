/* SPDX-License-Identifier: GPL-3.0-only */
/* A title: its banner, name, details and description, Play (or Resume, at the episode watched last), and below
   it the seasons as tabs (a pill gliding to the chosen one) over that season's episodes in a row. Back from the player it asks Cavea again, for the progress just made. */
#include "screens/screens.h"
#include "screens/common.h"
#include "core/app.h"
#include "core/cavea.h"
#include "core/hit.h"
#include "core/keys.h"
#include "core/store.h"
#include "core/tr.h"
#include "ui/gfx.h"
#include "ui/glass.h"
#include "ui/img.h"
#include "ui/text.h"
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define LEFT 100.0f
#define EW 360.0f
#define EH 203.0f
#define EGAP 28.0f
#define EPS_Y 750.0f
#define TABS_Y (EPS_Y - 92)
#define TABS_H 56.0f

static struct {
  CvTitle t;
  CvDetail *d;
  int loading, failed, zone /* 0 Play, 1 seasons, 2 episodes */, ep, starting, pending /* the episode being opened */;
  int btn /* zone 0: the one focused */, removing, listing /* the watchlist being changed */;
  char autoplay[40]; /* the episode to play once the title is here (Continue Watching) */
  float reloadIn;    /* back from the player: ask again after the last progress is in, -1 not */
  unsigned gen;
  Tween x, fade, tabX, tabW, tabS; /* tabS: how far the season tabs are scrolled */
  float tabMax; int tabFor; /* the season they were last brought into view for, -1 none */
  Nudge nudge;
  UiEdge edge; int epsMoved;
} T;

enum { B_PLAY, B_LIST /* signed in */, B_DROP /* opened from Continue Watching */, B_N };
static int has_btn(int b) { return b == B_PLAY ? T.d && T.d->neps : b == B_LIST ? cavea_signed_in() : T.t.historyId[0] != 0; }
static void scroll(void);
static void play(int ep);
static int next_of(int ep);
static void title_done(CvDetail *d, void *ud) {
  if ((unsigned)(uintptr_t)ud != T.gen) { cavea_detail_free(d); return; } /* left, or superseded */
  T.loading = 0;
  if (!d) { if (!T.d) T.failed = 1; return; } /* (a refresh failing keeps what is shown) */
  char keep[40] = "";
  if (T.d && T.zone) snprintf(keep, sizeof keep, "%s", T.d->eps[T.ep].id); /* a refresh: the episode picked stays */
  else if (T.autoplay[0]) snprintf(keep, sizeof keep, "%s", T.autoplay);
  cavea_detail_free(T.d);
  T.d = d;
  if (!T.t.banner[0]) snprintf(T.t.banner, sizeof T.t.banner, "%s", d->t.banner);
  T.ep = cavea_resume_episode(d->eps, d->neps);
  for (int i = 0; keep[0] && i < d->neps; i++) if (!strcmp(d->eps[i].id, keep)) T.ep = i;
  int go = T.autoplay[0] != 0;
  T.autoplay[0] = 0;
  if (go && d->neps && cavea_finished(&d->eps[T.ep])) { /* Continue Watching still names an episode seen to its end: the next one, if there is */
    int nx = next_of(T.ep);
    if (nx >= 0) T.ep = nx; else go = 0;
  }
  if (!has_btn(T.btn)) T.btn = d->neps || !has_btn(B_LIST) ? B_PLAY : B_LIST;
  scroll();
  if (go) play(T.ep);
}
static void load(void) {
  T.loading = 1; T.failed = 0;
  cavea_title(T.t.slug, title_done, (void *)(uintptr_t)T.gen);
}
static void enter(const void *params) {
  if (!params) { /* back from the player: as it was, then refreshed; a next episode still opening is dropped */
    T.gen++; T.starting = T.loading = T.listing = 0;
    if (T.d && cavea_signed_in()) T.reloadIn = 1.5f;
    return;
  }
  cavea_detail_free(T.d); T.d = NULL;
  T.gen++;
  T.t = *(const CvTitle *)params;
  snprintf(T.autoplay, sizeof T.autoplay, "%s", strcmp(store_get("contOpen", "play"), "page") ? T.t.episodeId : ""); /* (or its page, as Settings says) */
  T.zone = T.ep = T.starting = T.btn = T.removing = T.listing = 0; T.reloadIn = -1;
  tween_set(&T.x, 0); tween_set(&T.fade, 0); tween_set(&T.tabX, 0); tween_set(&T.tabW, 0);
  tween_set(&T.tabS, 0); T.tabFor = -1; T.epsMoved = 0;
  load();
}

/* Continue Watching holds an episode, not a series: with the last one removed, the series stays there by the episode
   watched before it. So the button names the one it removes. */
static const char *entry_name(char *out, size_t cap) {
  for (int i = 0; T.d && T.d->neps > 1 && i < T.d->neps; i++)
    if (!strcmp(T.d->eps[i].id, T.t.episodeId)) { snprintf(out, cap, "S%d E%d", T.d->eps[i].season, T.d->eps[i].episode); return out; }
  return NULL;
}
static void removed(int ok, const char *err, void *ud) {
  if ((unsigned)(uintptr_t)ud != T.gen) return;
  T.removing = 0;
  if (!ok) { app_toast(tr(err)); return; }
  T.t.historyId[0] = 0; if (T.btn == B_DROP) T.btn = B_PLAY;
  char ep[24], msg[160]; const char *en = entry_name(ep, sizeof ep);
  if (en) snprintf(msg, sizeof msg, tr("%s removed from your history"), en); else snprintf(msg, sizeof msg, tr("Removed from Continue Watching"));
  app_toast(msg);
  cavea_title(T.t.slug, title_done, (void *)(uintptr_t)T.gen); /* the episodes' progress as it is now */
}
static void remove_progress(void) {
  if (T.removing || !T.t.historyId[0]) return;
  T.removing = 1;
  cavea_drop_progress(T.t.historyId, removed, (void *)(uintptr_t)T.gen);
}

static void listed(int ok, int on, const char *err, void *ud) {
  if ((unsigned)(uintptr_t)ud != T.gen) return;
  T.listing = 0;
  if (!ok) {
    app_toast(tr(err));
    if (!cavea_signed_in()) { T.btn = B_PLAY; if (app_screen() == SCR_TITLE) app_go(SCR_LOGIN, NULL); }
    return;
  }
  if (T.d) T.d->t.listed = on;
  app_toast(tr(on ? "Added to your watchlist" : "Removed from your watchlist"));
}
static void change_list(void) {
  if (T.listing || !has_btn(B_LIST)) return;
  T.listing = 1;
  cavea_watchlist_set(T.d->t.id, !T.d->t.listed, listed, (void *)(uintptr_t)T.gen);
}

static int next_of(int ep) { return ep + 1 < T.d->neps && !T.d->eps[ep + 1].soon ? ep + 1 : -1; }
static void play_next(void) {
  int n = T.d ? next_of(T.ep) : -1;
  if (n < 0) { player_next_failed(); return; }
  play(n);
}
static void stream_ready(const VidSource *src, const CvWatch *w, const char *err, void *ud) {
  if ((unsigned)(uintptr_t)ud != T.gen) return;
  T.starting = 0;
  if (!src) {
    if ((!strcmp(err, CV_NOT_OPENED) || !strcmp(err, CV_NEEDS_PLAN)) && cavea_lock(&T.d->eps[T.pending]) == CV_BUY) err = "Buy it on cavea.plus to watch it here";
    app_toast_for(tr(err), 5);
    if (app_screen() == SCR_PLAYER) player_next_failed();
    else if (app_screen() == SCR_TITLE && !cavea_signed_in()) app_go(SCR_LOGIN, NULL);
    else T.reloadIn = 1.5f; /* (a watchlist change whose answer play() dropped) */
    return;
  }
  if (cavea_lock(&T.d->eps[T.pending]) == CV_SUBSCRIBE) cavea_plan(NULL, NULL); /* it opened all the same: subscribed since */
  T.ep = T.pending; scroll();
  const CvEpisode *e = &T.d->eps[T.ep];
  PlayerParams p = { .src = *src, .w = *w };
  snprintf(p.title, sizeof p.title, "%s", T.d->t.name);
  if (T.d->neps > 1) { snprintf(p.sub, sizeof p.sub, "S%d:E%d", e->season, e->episode); snprintf(p.epName, sizeof p.epName, "%s", e->name); }
  int n = next_of(T.ep);
  if (n >= 0) { snprintf(p.next, sizeof p.next, "S%d E%d", T.d->eps[n].season, T.d->eps[n].episode); p.playNext = play_next; }
  if (T.d->neps > 1) { p.eps = T.d->eps; p.neps = T.d->neps; p.ep = T.ep; p.playEp = play; }
  if (app_screen() == SCR_PLAYER) app_back(); /* the next episode: in place of the one that ended */
  app_go(SCR_PLAYER, &p);
}
static void play(int ep) {
  if (!T.d || !T.d->neps || T.starting) return;
  if (!cavea_signed_in()) { app_toast(tr("Sign in to watch")); app_go(SCR_LOGIN, NULL); return; }
  T.pending = ep; T.starting = 1; T.removing = T.listing = 0; T.reloadIn = -1;
  T.gen++; /* (an older answer, a refresh included, no longer counts) */
  cavea_episode_stream(T.d->eps[ep].id, stream_ready, (void *)(uintptr_t)T.gen);
}

/* the seasons: where each starts in eps (in order) and how many episodes it has */
#define MAX_SEASONS 64
static int seasons(int *start, int *count) {
  int n = 0;
  for (int i = 0; T.d && i < T.d->neps; i++) {
    if (!n || T.d->eps[i].season != T.d->eps[start[n - 1]].season) { if (n == MAX_SEASONS) break; start[n] = i; count[n++] = 0; }
    count[n - 1]++;
  }
  return n;
}
static int season_of(int ep, const int *start, int n) { int s = 0; for (int i = 0; i < n; i++) if (start[i] <= ep) s = i; return s; }
static int fit_eps(void) { return (int)((SB_W - LEFT) / (EW + EGAP)) - 1; } /* episodes in view, the last whole one not counted */
static void scroll(void) {
  int st[MAX_SEASONS], ct[MAX_SEASONS], n = seasons(st, ct), s = season_of(T.ep, st, n);
  int fit = fit_eps(), first = T.ep - st[s] - fit + 1;
  if (first < 0) first = 0;
  tween_to(&T.x, (float)first, 0.35f, EASE_ROW);
}
/* the pointer: pointing focuses (nothing scrolls under the hand), a click is OK; a season's tab is chosen by a click */
static void ptr_btn(int b, int u) { (void)u; T.zone = 0; T.btn = b; }
static void ptr_tabs(int a, int b) { (void)a; (void)b; T.zone = 1; }
static void ptr_season(int s, int u) {
  (void)u; int st[MAX_SEASONS], ct[MAX_SEASONS], n = seasons(st, ct);
  if (s >= n) return;
  T.zone = 1; if (season_of(T.ep, st, n) != s) { T.ep = st[s]; scroll(); }
}
static void ptr_ep(int i, int u) { (void)u; if (T.d && i < T.d->neps) { T.zone = 2; T.ep = i; } }
static void ptr_none(int a, int b) { (void)a; (void)b; }
/* the pointer at the edge of the episodes (0) or of the season tabs (1) scrolls them; the episodes stop on a whole one,
   the focused one kept in view */
static void edge_done(void) {
  if (!T.epsMoved) return;
  T.epsMoved = 0;
  int st[MAX_SEASONS], ct[MAX_SEASONS], n = seasons(st, ct);
  if (!n) return;
  int s = season_of(T.ep, st, n), first = (int)(T.x.v + 0.5f), last = first + fit_eps(), c = T.ep - st[s];
  tween_to(&T.x, (float)first, 0.2f, EASE_OUT);
  if (T.zone != 2) return; /* (Play keeps the episode it names) */
  if (last > ct[s] - 1) last = ct[s] - 1;
  if (c < first) c = first;
  if (c > last) c = last;
  T.ep = st[s] + c;
}
static void edge_tick(float dt) {
  int row = -1, st[MAX_SEASONS], ct[MAX_SEASONS], n = seasons(st, ct);
  if (n && T.d->neps > 1 && app_pointer_on()) {
    float px, py; app_pointer_at(&px, &py);
    row = py >= EPS_Y && py < EPS_Y + EH + 60 ? 0 : n > 1 && py >= TABS_Y - 10 && py < TABS_Y + TABS_H + 10 ? 1 : -1;
  }
  if (row == 1) {
    edge_done();
    float pos = ui_edge_scroll(&T.edge, 1, T.tabS.v, T.tabMax, dt);
    if (T.edge.going) tween_set(&T.tabS, pos);
    return;
  }
  float step = EW + EGAP, max = row ? 0 : (ct[season_of(T.ep, st, n)] - fit_eps() - 1) * step;
  float pos = ui_edge_scroll(&T.edge, row, T.x.v * step, max, dt);
  if (T.edge.going) { tween_set(&T.x, pos / step); T.epsMoved = 1; } else edge_done();
}

static int key(int k) {
  edge_done();
  if (k == K_BACK) { T.gen++; return 0; } /* leaving: answers still on their way no longer count */
  if (!T.d) { if (k == K_OK && T.failed) load(); return 0; }
  int many = T.d->neps > 1, st[MAX_SEASONS], ct[MAX_SEASONS], n = seasons(st, ct), s = season_of(T.ep, st, n);
  switch (k) {
  case K_OK:
    if (T.zone == 1) { T.zone = 2; scroll(); return 1; } /* a season: into its episodes */
    if (T.zone == 0 && T.btn == B_LIST) { change_list(); return 1; }
    if (T.zone == 0 && T.btn == B_DROP) { remove_progress(); return 1; }
    play(T.ep); return 1;
  case K_PLAY: case K_PLAYPAUSE: play(T.ep); return 1;
  case K_DOWN:
    if (T.zone == 0 && many) T.zone = n > 1 ? 1 : 2;
    else if (T.zone == 1) T.zone = 2;
    else nudge_start(&T.nudge, k);
    if (T.zone == 2) scroll(); /* (the pointer may have left it out of view) */
    return 1;
  case K_UP:
    if (T.zone == 2 && n > 1) T.zone = 1; else if (T.zone) T.zone = 0; else nudge_start(&T.nudge, k);
    return 1;
  case K_LEFT: case K_RIGHT: {
    int d = k == K_RIGHT ? 1 : -1;
    if (T.zone == 0) { int b = T.btn + d; while (b >= 0 && b < B_N && !has_btn(b)) b += d; if (b >= 0 && b < B_N) { T.btn = b; return 1; } }
    if (T.zone == 1 && s + d >= 0 && s + d < n) { T.ep = st[s + d]; scroll(); } /* another season: from its first episode */
    else if (T.zone == 2 && T.ep + d >= st[s] && T.ep + d < st[s] + ct[s]) { T.ep += d; scroll(); }
    else nudge_start(&T.nudge, k);
    return 1;
  }
  default: return 0;
  }
}
static void tick(float dt) {
  tween_tick(&T.x, dt); tween_tick(&T.fade, dt); tween_tick(&T.tabX, dt); tween_tick(&T.tabW, dt); tween_tick(&T.tabS, dt); nudge_tick(&T.nudge, dt);
  edge_tick(dt);
  if (T.reloadIn >= 0 && (T.reloadIn -= dt) < 0) { T.reloadIn = -1; cavea_title(T.t.slug, title_done, (void *)(uintptr_t)T.gen); }
  if (T.t.banner[0] && img_loaded(T.t.banner) && !T.fade.on && T.fade.v < 1) tween_to(&T.fade, 1, 0.5f, EASE_OUT);
}

static void draw(void) {
  ui_backdrop(T.t.banner, T.fade.v);
  const char *name = T.d ? T.d->t.name : T.t.name;
  ui_name(name, LEFT, 200, 72);
  if (!T.d) {
    if (T.loading) ui_spinner(LEFT + 40, 360, 26, 1);
    else if (T.failed) { text_draw(tr("cavea.plus did not answer: OK to try again"), LEFT, 320, 30, 500, WHITE_A(200), 0, 1400, ALIGN_LEFT); hit_add(LEFT, 300, 1400, 80, ptr_none, 0, 0); }
    return;
  }
  float y = 300;
  float bw = ui_access_badge(T.d->t.access, T.d->t.bought, LEFT, y - 2, 38, 1);
  if (bw) bw += 16;
  if (T.d->meta[0] || bw) { text_draw(T.d->meta, LEFT + bw, y, 28, 500, WHITE_A(200), 0, 1100 - bw, ALIGN_LEFT); y += 44; }
  if (T.d->genres[0]) { text_draw(T.d->genres, LEFT, y, 26, 500, ACC3 | 0xff000000u, 0, 1100, ALIGN_LEFT); y += 50; }
  text_draw_wrapped(T.d->description, LEFT, y, 960, 4, 27, 400, WHITE_A(185), 0, ALIGN_LEFT, 38);

  const CvEpisode *e = T.d->neps ? &T.d->eps[T.ep] : NULL;
  CvLock lock = e ? cavea_lock(e) : CV_OPEN;
  int resume = e && !lock && cavea_resume_at(e->at, e->progress, e->creditsStart) > 0;
  const char *verb = tr(lock == CV_SUBSCRIBE ? "Subscribe" : lock == CV_BUY ? "Buy" : resume ? "Resume" : "Play");
  char label[96]; snprintf(label, sizeof label, "%s", verb);
  if (e && T.d->neps > 1) snprintf(label, sizeof label, "%s  S%d E%d", verb, e->season, e->episode);
  const char *shown = T.starting ? tr("Opening…") : label;
  float bx = LEFT + (!T.zone ? nudge_x(&T.nudge) : 0), by = 560 + (!T.zone ? nudge_y(&T.nudge) : 0);
  float after = bx;
  for (int b = 0; b < B_N; b++) {
    if (!has_btn(b)) continue;
    char ep[24], rl[96]; const char *l = shown, *ic = lock ? "lock" : "play";
    if (b == B_LIST) { int on = T.d->t.listed; l = tr(on ? "On your watchlist" : "Add to watchlist"); ic = on ? "check" : "plus"; }
    if (b == B_DROP) {
      const char *en = entry_name(ep, sizeof ep);
      if (en && !T.removing) snprintf(rl, sizeof rl, tr("Remove %s from history"), en); else snprintf(rl, sizeof rl, "%s", T.removing ? tr("Removing…") : tr("Remove from Continue Watching"));
      l = rl; ic = "close";
    }
    if (after > bx) after += 20;
    float w = ui_button_w(l, ic);
    ui_button(l, ic, after, by, 72, T.zone == 0 && T.btn == b);
    hit_add(after, 560, w, 72, ptr_btn, b, 0);
    after += w;
  }
  if (T.starting) ui_spinner(after + 50, by + 36, 18, 1);
  else if (resume && cavea_left(e) > 0) {
    float px = after + 30, pw = 220;
    gfx_rrect(px, by + 33, pw, 6, 3, WHITE_A(60));
    gfx_rrect(px, by + 33, pw * e->progress, 6, 3, ACC);
    char left[64], tl[24]; ui_fmt_time(cavea_left(e), tl, sizeof tl); snprintf(left, sizeof left, tr("%s left"), tl);
    text_draw(left, px + pw + 18, by + 20, 24, 500, WHITE_A(190), 0, 300, ALIGN_LEFT);
  }

  if (T.d->neps > 1) {
    int st[MAX_SEASONS], ct[MAX_SEASONS], n = seasons(st, ct), s = season_of(T.ep, st, n);
    if (n > 1) { /* the seasons: a pill each, one more gliding under the chosen one (the accent while they have the focus) */
      float th = TABS_H, ty = TABS_Y, tx = LEFT, xs[MAX_SEASONS], ws[MAX_SEASONS];
      char lb[MAX_SEASONS][48];
      for (int i = 0; i < n; i++) {
        snprintf(lb[i], sizeof lb[i], tr("Season %d"), T.d->eps[st[i]].season);
        ws[i] = text_width(lb[i], 26, 700, 0) + 56; xs[i] = tx; tx += ws[i] + 14;
      }
      T.tabMax = tx - 14 > SB_W - LEFT ? tx - 14 - (SB_W - LEFT) : 0;
      if (T.tabFor != s) { /* many: the chosen one in view */
        float to = T.tabS.to;
        if (xs[s] + ws[s] - to > SB_W - LEFT) to = xs[s] + ws[s] - (SB_W - LEFT);
        if (xs[s] - to < LEFT) to = xs[s] - LEFT;
        if (T.tabFor < 0) tween_set(&T.tabS, to); else tween_to(&T.tabS, to, GLIDE_DUR, GLIDE_EASE);
        T.tabFor = s;
      }
      float shift = T.tabS.v;
      if (!T.tabW.v) { tween_set(&T.tabX, xs[s]); tween_set(&T.tabW, ws[s]); }
      else { tween_to(&T.tabX, xs[s], GLIDE_DUR, GLIDE_EASE); tween_to(&T.tabW, ws[s], GLIDE_DUR, GLIDE_EASE); }
      int tf = T.zone == 1; float nx = tf ? nudge_x(&T.nudge) : 0;
      for (int i = 0; i < n; i++) if (xs[i] - shift < SB_W && xs[i] + ws[i] - shift > 0) ui_glass(xs[i] - shift + nx, ty, ws[i], th, th / 2, 1, i % 7);
      float px = T.tabX.v - shift + nx;
      if (tf) lglass_accent(px, ty, T.tabW.v, th, th / 2, 1);
      else { gfx_rrect(px, ty, T.tabW.v, th, th / 2, WHITE_A(56)); gfx_ring(px, ty, T.tabW.v, th, th / 2, 2, WHITE_A(150)); }
      for (int i = 0; i < n; i++) hit_add_act(xs[i] - shift, ty, ws[i], th, ptr_tabs, ptr_season, i, 0);
      for (int i = 0; i < n; i++)
        text_draw(lb[i], xs[i] - shift + nx + ws[i] / 2, ty + (th - text_line_height(26)) / 2, 26, 700, i == s && tf ? ACC_FG : WHITE_A(i == s ? 255 : 200), 0, 0, ALIGN_CENTER);
    } else text_draw(tr("Episodes"), LEFT, EPS_Y - 56, 30, 700, WHITE_A(230), 0, 800, ALIGN_LEFT);
    for (int i = st[s]; i < st[s] + ct[s]; i++) {
      float x = LEFT + (i - st[s] - T.x.v) * (EW + EGAP);
      if (x > SB_W || x + EW < 0) continue;
      int f = T.zone == 2 && i == T.ep;
      float nx = f ? nudge_x(&T.nudge) : 0;
      ui_card(T.d->eps[i].thumb, x + nx, EPS_Y, EW, EH, 14, f, 1);
      if (T.d->eps[i].progress > 0) ui_progress(x + nx, EPS_Y, EW, EH, T.d->eps[i].progress);
      if (strcmp(T.d->eps[i].access, T.d->t.access)) ui_access_badge(T.d->eps[i].access, T.d->eps[i].bought, x + nx + 10, EPS_Y + 10, 30, 1);
      char n[48]; snprintf(n, sizeof n, tr("Episode %d"), T.d->eps[i].episode);
      text_draw(n, x + nx, EPS_Y + EH + 22, 26, f ? 700 : 500, WHITE_A(f ? 255 : 190), 0, EW, ALIGN_LEFT);
      hit_add(x, EPS_Y, EW, EH + 60, ptr_ep, i, 0);
    }
  }
}

static Screen S = { .enter = enter, .key = key, .tick = tick, .draw = draw };
Screen *title_screen(void) { return &S; }
