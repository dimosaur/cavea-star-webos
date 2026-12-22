/* SPDX-License-Identifier: GPL-3.0-only */
/* The player: the picture on the TV's video plane under a see-through page, and over it StremioOrigin's controls
   (its player.c, cut down to what a Cavea episode needs): the title at the bottom left, the clock and when it ends
   at the top right, the bar with the time, and a row of glass buttons whose accent pill glides to the focused one
   and opens to show its name. Left / Right seek in steps that grow while held (the pill over the knob says how far),
   landing 1.2 s after the last press; OK plays / pauses; Up / Down bring the controls, the focus on the bar, the
   buttons below it. Subtitles, Audio, Quality and Episodes open a panel on the right; what is chosen there is kept for the
   next films, and so is how the subtitles look, set on a card at the top (substyle.c). Where Cavea says when the intro
   is, OK skips it.
   Cavea hears how far the watch got as the website tells it: every 15 s of playing, after a seek, on pause and on
   leaving. At the credits the next episode is offered, counting down (Back stops the count, the offer stays). */
#include "screens/screens.h"
#include "screens/common.h"
#include "screens/substyle.h"
#include "core/app.h"
#include "core/keys.h"
#include "core/store.h"
#include "core/tr.h"
#include "ui/gfx.h"
#include "ui/glass.h"
#include "ui/icon.h"
#include "ui/text.h"
#include "video/video.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define HIDE_SECS 5.0
#define COMMIT_SECS 1.2
#define SAVE_EVERY 15.0
#define NEXT_TAIL 15.0 /* no credits known, and no count to the next one: it is offered this long before the end */
#define INTRO_SECS 3.0f /* its button fills this long, then the intro is skipped by itself */
#define MAX_SPANS 48
#define MAXBTN 7
#define SLOW_AFTER 2.0 /* waiting in the middle of a film this long: the connection is called slow */
#define SLOW_OPEN 12.0 /* (opening takes a while by itself) */
#define BX 72.0f
#define ROW_TOP (SB_H - 54 - 94)
#define PR_H 72.0f
#define PAN_HEAD 92.0f
#define PAN_PAD 20.0f
#define LANG_H 72.0f
#define EP_H 114.0f
#define INTRO_MAX 300 /* a longer one is a mistake in Cavea's times */

typedef struct { const char *id, *icon; char lb[96]; int big, nx; float x0, y, w, lw; Tween dx; } Btn;

static struct {
  PlayerParams p;
  char manifest[256], license[256], headers[16384];
  /* the controls: shown, the row with the focus (0 the buttons, 1 the bar), the button, when they hide */
  int osd, row, bIdx, skm /* the bar alone, for a seek made with the controls away */;
  double hideAt;
  Btn btns[MAXBTN]; int nbtn;
  /* seeking: where the presses add up to (-1 none), their direction and run, when it lands */
  double seekT, lastKeyAt, commitAt; int seekDir, rep; char seekTxt[40];
  Tween dim, dimT, ttlA, barA, barY, btnA, btnY, topR, knA, skA, bufA, pzA, focX, focY, focW, focH, focA, tipA, prA, prB;
  float sv, lx; /* the focus pill's stretch */
  int focSeen; char tip[96]; double tipAt;
  Nudge nudge;
  /* the progress: the spans played ("start end"), the one playing from spanFrom (-1 none), the time last sent */
  char spans[MAX_SPANS][48]; int nspans;
  double spanFrom, savedAt;
  int saveSoon;
  char told[40]; /* the episode Cavea keeps no place in: said once each time it is opened */
  /* the next episode: offered at the credits, counting down; HELD: the count stopped, the offer stays */
  enum { NEXT_NONE, NEXT_COUNTING, NEXT_HELD, NEXT_ASKED, NEXT_OFF } next;
  int stay; /* Back stopped the count: the end does not start the next episode either */
  double left, count; int prIdx; /* the seconds left of the count, and all of it; 0 stay here, 1 the next episode */
  int ended;
  char opening[32]; int chosen; /* the episode asked for; from the list, not the next one by itself */
  int introOff;                 /* the intro skipped, or its offer sent away */
  int introBy;                  /* so once already: gone back to, it is not skipped by itself */
  VidTracks tr;
  /* the panel on the right, its focused row; the episodes': the season shown, from epS on, epN of them */
  enum { PAN_NONE, PAN_SUBS, PAN_AUDIO, PAN_QUAL, PAN_EPS } pan, panShown /* (still fading out) */;
  int panIdx, epS, epN;
  int sty, styShown;            /* the subtitle style being set on its card, the panel and the controls away (-1 none) */
  Tween panA, panY, panHl, inA, subB, styA;
  float dt, introT; /* (how long its button has been filling) */
  double waitAt; /* since when the picture is waited for, 0 not */
  int shown, hold; /* it has played since it was opened; paused as it was opened again: until it is */
} P;

static double now_(void) { return app_now(); }
static int waiting(void) { return video_state() == VID_LOADING || video_starved(); }
static int paused(void) { return video_state() == VID_PAUSED; }
static int auto_next(void) { return strcmp(store_get("autoNext", "true"), "false") != 0; }
static double next_secs(void) { return atof(store_get("nextSecs", "6")); }
/* where the next episode is offered: the credits, or (most titles name none) shortly before the end */
static double next_from(void) {
  double d = video_duration();
  return P.p.w.creditsStart > 0 ? P.p.w.creditsStart : d > 60 ? d - (auto_next() ? next_secs() : NEXT_TAIL) : d;
}

/* ---- the progress Cavea keeps ---- */
static void span_close(double to) {
  if (P.spanFrom >= 0 && to > P.spanFrom + 0.5) {
    if (P.nspans == MAX_SPANS) { memmove(P.spans[0], P.spans[1], sizeof P.spans[0] * (MAX_SPANS - 1)); P.nspans--; }
    snprintf(P.spans[P.nspans++], sizeof P.spans[0], "%.3f %.3f", P.spanFrom, to);
  }
  P.spanFrom = -1;
}
static void save(int now) {
  if (!P.p.w.episodeId[0]) return;
  if (!P.nspans && P.spanFrom < 0) return; /* nothing played: Cavea keeps the place it has */
  double t = video_time(), dur = video_duration();
  if (!(dur > 0)) return;
  const char *list[MAX_SPANS + 1]; int n = 0;
  for (int i = 0; i < P.nspans; i++) list[n++] = P.spans[i];
  char open[48];
  if (P.spanFrom >= 0 && t > P.spanFrom + 0.5) { snprintf(open, sizeof open, "%.3f %.3f", P.spanFrom, t); list[n++] = open; }
  cavea_progress(&P.p.w, video_state() == VID_ENDED ? dur : t, dur, list, n, now);
  P.savedAt = t; P.saveSoon = 0;
}

/* ---- the buttons: play / pause (big), the next episode, from the beginning, then what the stream and the title have ---- */
static void build_btns(void) {
  int i = 0;
  #define B(ID, IC, LB, BIG, NX) do { Btn *b = &P.btns[i++]; b->id = ID; b->icon = IC; snprintf(b->lb, sizeof b->lb, "%s", LB); b->big = BIG; b->nx = NX; tween_set(&b->dx, 0); } while (0)
  B("pp", "p_pause", "", 1, 0);
  if (P.p.playNext) B("nxt", "p_next", tr("Next episode"), 0, 1);
  B("beg", "restart", tr("Play from the beginning"), 0, 1);
  if (P.tr.nsubs) B("subs", "p_subs", tr("Subtitles"), 0, 1);
  if (P.tr.naudio > 1) B("aud", "p_aud", tr("Audio"), 0, 1);
  B("qual", "p_qual", tr("Quality"), 0, 1);
  if (P.p.playEp) B("eps", "p_eps", tr("Episodes"), 0, 1);
  #undef B
  P.nbtn = i;
  float x = BX;
  for (int k = 0; k < i; k++) {
    Btn *b = &P.btns[k];
    b->lw = b->lb[0] ? text_width(b->lb, 24, 700, 0) + 22 : 0; b->w = b->big ? 94 : 78;
    if (b->nx) x += 8;
    b->x0 = x; b->y = ROW_TOP + (94 - b->w) / 2; x += b->w + (b->big ? 20 : 0);
  }
}
static void foc_update(void) {
  int fi = P.bIdx < P.nbtn ? P.bIdx : P.nbtn - 1;
  if (fi < 0) return;
  /* the focused button opens into a pill with its name: the ones after it slide aside, the pill follows */
  int show = P.osd && P.row == 0; float lw = show ? P.btns[fi].lw : 0;
  for (int k = 0; k < P.nbtn; k++) tween_to(&P.btns[k].dx, k > fi ? lw : 0, 0.32f, EASE_WEB);
  float x = P.btns[fi].x0, y = P.btns[fi].y, sz = P.btns[fi].w / 76;
  if (!P.focSeen) { tween_set(&P.focX, x); tween_set(&P.focY, y); tween_set(&P.focW, (76 + lw) * sz); tween_set(&P.focH, 76 * sz); P.focSeen = 1; }
  else { tween_to(&P.focX, x, 0.32f, EASE_WEB); tween_to(&P.focY, y, 0.32f, EASE_WEB); tween_to(&P.focW, (76 + lw) * sz, 0.32f, EASE_WEB); tween_to(&P.focH, 76 * sz, 0.32f, EASE_WEB); }
  tween_to(&P.focA, show ? 1 : 0, 0.18f, EASE_CSS_EASE);
  if (strcmp(P.tip, P.btns[fi].lb)) { snprintf(P.tip, sizeof P.tip, "%s", P.btns[fi].lb); P.tipAt = now_(); }
  tween_to(&P.tipA, lw > 0 ? 1 : 0, 0.14f, EASE_CSS_EASE);
}

/* ---- the controls ---- */
static void arm_hide(void) { P.hideAt = now_() + HIDE_SECS; }
static void show_osd(void) { /* appearing, the bar has the focus: Left / Right seek and OK pauses, as without them */
  if (!P.osd) { P.row = 1; P.bIdx = 0; }
  P.osd = 1; P.skm = 0; arm_hide();
}
static void hide_osd(void) { P.osd = 0; }
static void toggle(void) {
  if (paused()) video_play();
  else if (video_state() == VID_PLAYING) { video_pause(); span_close(video_time()); save(0); }
}

/* ---- seeking: presses add up (faster while held) and land 1.2 s after the last one ---- */
void player_seek_text(double by, char *out, size_t cap) {
  int dd = (int)(by + (by >= 0 ? 0.5 : -0.5)), a = dd < 0 ? -dd : dd;
  char sg = dd >= 0 ? '+' : '-';
  if (a >= 60 && a % 60) snprintf(out, cap, tr("%c%dm %ds"), sg, a / 60, a % 60);
  else if (a >= 60) snprintf(out, cap, tr("%c%dm"), sg, a / 60);
  else snprintf(out, cap, tr("%c%ds"), sg, a);
}
static void seek_text(void) { player_seek_text(P.seekT - video_time(), P.seekTxt, sizeof P.seekTxt); }
int player_seek_step(void) { int s = atoi(store_get("seekStep", "10")); return s > 0 ? s : 10; }
static void seek_by(int dir) {
  double d = video_duration(); if (d <= 0) return;
  double n = now_(); int step = player_seek_step();
  P.rep = (n - P.lastKeyAt < 0.4 && dir == P.seekDir) ? P.rep + 1 : 0; P.lastKeyAt = n; P.seekDir = dir;
  step *= P.rep < 4 ? 1 : P.rep < 10 ? 3 : 6;
  double base = P.seekT >= 0 ? P.seekT : video_time();
  P.seekT = base + dir * step; if (P.seekT < 0) P.seekT = 0; if (P.seekT > d - 1) P.seekT = d - 1;
  if (P.osd) arm_hide(); else P.skm = 1;
  seek_text(); P.commitAt = n + COMMIT_SECS;
}
static void commit_seek(void) {
  if (P.seekT < 0) return;
  double t = P.seekT; P.seekT = -1; P.skm = 0;
  span_close(video_time()); P.introOff = 0;
  if (P.next != NEXT_ASKED && t < next_from()) { P.next = NEXT_NONE; P.stay = 0; } /* back before the offer: it comes again there */
  else if (P.next == NEXT_COUNTING && P.p.w.creditsStart <= 0) P.left = fmax(P.left, video_duration() - t); /* (no credits: the count ends with the film) */
  video_seek(t); P.saveSoon = 1;
}
static void cancel_seek(void) { P.seekT = -1; P.skm = 0; }

/* ---- the intro ---- */
static int intro_is(const char *how) { return !strcmp(store_get("skipIntro", "show"), how); }
static int intro_offered(void) {
  if (intro_is("off")) return 0;
  double t = video_time(), a = P.p.w.introStart, b = P.p.w.introEnd;
  return b > 0 && b - a <= INTRO_MAX && b < video_duration() - 1 && !P.introOff && P.seekT < 0 && video_state() == VID_PLAYING && t >= a && t < b - 1;
}
static void skip_intro(void) { span_close(video_time()); P.introOff = P.introBy = 1; video_seek(P.p.w.introEnd); P.saveSoon = 1; }

/* ---- the next episode ---- */
static int offered(void) { return P.next == NEXT_COUNTING || P.next == NEXT_HELD || P.next == NEXT_ASKED; }
static void go_next(void) {
  if (P.next == NEXT_ASKED || !P.p.playNext) return;
  P.next = NEXT_ASKED; P.chosen = 0; /* the title page replaces this player once the stream is there */
  snprintf(P.opening, sizeof P.opening, "%s", P.p.next);
  P.p.playNext();
}
static int may_count(void) { return auto_next() && !P.pan && P.sty < 0; }
static void offer_next(void) {
  if (!P.p.playNext) return;
  P.next = may_count() ? NEXT_COUNTING : NEXT_HELD; P.prIdx = 1;
  P.left = P.count = P.p.w.creditsStart > 0 ? next_secs() : fmax(next_secs(), video_duration() - video_time());
}
static int offer_keys(void) { return !P.osd && (P.next == NEXT_COUNTING || P.next == NEXT_HELD); } /* the offer has the keys while the controls are away */
static void from_start(void) { cancel_seek(); span_close(video_time()); if (P.next != NEXT_ASKED) { P.next = NEXT_NONE; P.stay = 0; } P.introOff = P.introBy = 0; video_seek(0); if (paused()) video_play(); P.saveSoon = 1; }
static void prompt_go(void) { if (P.prIdx == 1) go_next(); else P.next = NEXT_OFF; }

/* ---- the picture's quality ---- */
/* the "quality" setting: the picture's lines, the film's nearest at most and kept; "" Auto, as the connection carries.
   The panel offers Auto and the film's own */
#define MAX_Q 8
static int q_rows(int *lines) { /* the lines of the rows after Auto; how many */
  int l[MAX_Q], n = video_lines(l, MAX_Q), k = 0;
  if (n <= 0) { lines[0] = 1080; lines[1] = 720; lines[2] = 480; return 3; } /* not known yet */
  for (int i = 0; i < n; i++) if (l[i] <= 1080) lines[k++] = l[i];
  return k;
}
static int quality(void) { /* the row in effect */
  int want = atoi(store_get("quality", "")), l[MAX_Q], n = q_rows(l);
  if (!want) return 0;
  for (int i = 0; i < n; i++) if (l[i] <= want) return i + 1;
  return n;
}
static const char *q_label(int i) {
  static char b[48]; int l[MAX_Q] = { 0 }; q_rows(l);
  if (i) snprintf(b, sizeof b, "%dp", l[i - 1]); else snprintf(b, sizeof b, "%s", tr("Auto"));
  return b;
}
static void load(double start) {
  VidSource s = { P.manifest, P.license[0] ? P.license : NULL, P.headers[0] ? P.headers : NULL, start,
                  store_get("playAudio", ""), store_get("playSubs", ""), atoi(store_get("quality", "")) };
  P.waitAt = 0; P.shown = 0; video_load(&s);
}
static void reopen(void) { /* the stream takes it as it opens: opened again where it stands */
  if (video_state() == VID_ENDED) return;
  double at = video_time(); int still = paused() || P.hold;
  cancel_seek(); span_close(at); save(0);
  if (P.headers[0]) snprintf(P.headers, sizeof P.headers, "%s", cavea_stream_headers()); /* (the session can have been renewed since) */
  load(at); if ((P.hold = still)) video_pause();
}

/* ---- the panel: subtitles, audio, quality, episodes ---- */
static int pan_langs(void) { return P.tr.nsubs + 1; } /* the subtitles' rows: Off, the languages, then their look */
static int pan_rows(void) { return P.panShown == PAN_SUBS ? pan_langs() + SUB_NSTYLES : P.panShown == PAN_AUDIO ? P.tr.naudio : P.panShown == PAN_QUAL ? 1 + q_rows((int[MAX_Q]){ 0 }) : P.epN; }
static int pan_on(void) { return P.panShown == PAN_SUBS ? P.tr.sub + 1 : P.panShown == PAN_AUDIO ? P.tr.audio : P.panShown == PAN_QUAL ? quality() : P.p.ep - P.epS; } /* the row in use */
static void pan_season(int of) { /* the season of that episode */
  int s = P.p.eps[of].season, a = of, b = of;
  while (a > 0 && P.p.eps[a - 1].season == s) a--;
  while (b + 1 < P.p.neps && P.p.eps[b + 1].season == s) b++;
  P.epS = a; P.epN = b - a + 1;
}
static SbRect pan_box(void) {
  if (P.panShown == PAN_EPS) return rect(SB_W - 72 - 780, 72, 780, SB_H - 144);
  float h = fminf(SB_H - 144, PAN_HEAD + pan_rows() * LANG_H + PAN_PAD);
  return rect(SB_W - 72 - 560, SB_H - 72 - h, 560, h);
}
static void pan_glide(int jump) { /* the highlight to the focused row, the list so that it and one more are seen */
  float rh = P.pan == PAN_EPS ? EP_H : LANG_H, room = pan_box().h - PAN_HEAD - PAN_PAD, max = pan_rows() * rh - room, y = P.panIdx * rh, to = P.panY.to;
  if (y - rh < to) to = y - rh;
  if (y + 2 * rh > to + room) to = y + 2 * rh - room;
  to = clampf(to, 0, max > 0 ? max : 0);
  if (jump) { tween_set(&P.panY, to); tween_set(&P.panHl, y); }
  else { tween_to(&P.panY, to, GLIDE_DUR, GLIDE_EASE); tween_to(&P.panHl, y, GLIDE_DUR, GLIDE_EASE); }
}
static void pan_open(int pan) {
  P.pan = P.panShown = pan;
  if (pan == PAN_EPS) pan_season(P.p.ep);
  if (P.next == NEXT_COUNTING) P.next = NEXT_HELD;
  P.panIdx = pan_on(); if (P.panIdx < 0) P.panIdx = 0;
  tween_set(&P.panY, 0); pan_glide(1);
}
static void sty_open(int k) { P.pan = PAN_NONE; P.osd = 0; P.sty = P.styShown = k; }
static void sty_key(int k) { /* OK: done; Back: to its row in the panel */
  if (k == K_OK) P.sty = -1;
  else if (k == K_BACK) { int row = pan_langs() + P.sty; P.sty = -1; show_osd(); pan_open(PAN_SUBS); P.panIdx = row; pan_glide(1); }
  else if (!substyle_key(P.sty, k)) nudge_start(&P.nudge, k);
}
static void pan_choose(void) {
  int i = P.panIdx, was = P.pan;
  if (was == PAN_EPS) {
    int ep = P.epS + i;
    if (P.p.eps[ep].soon) { app_toast(tr("This episode is not out yet")); return; }
    if (ep != P.p.ep && P.next != NEXT_ASKED) {
      P.next = NEXT_ASKED; P.chosen = 1;
      snprintf(P.opening, sizeof P.opening, "S%d E%d", P.p.eps[ep].season, P.p.eps[ep].episode);
      P.p.playEp(ep);
    }
  } else if (was == PAN_SUBS && i >= pan_langs()) { sty_open(i - pan_langs()); return; }
  else if (was == PAN_SUBS) { video_set_sub(i - 1); store_set("playSubs", i ? P.tr.subLang[i - 1] : ""); }
  else if (was == PAN_AUDIO) { video_set_audio(i); store_set("playAudio", P.tr.audioLang[i]); }
  else if (i != quality()) {
    int l[MAX_Q]; char v[12] = ""; q_rows(l);
    if (i) snprintf(v, sizeof v, "%d", l[i - 1]);
    store_set("quality", v); reopen();
  }
  P.pan = PAN_NONE;
}
static void pan_key(int k) {
  if (k == K_BACK) P.pan = PAN_NONE;
  else if (k == K_OK) pan_choose();
  else if (k == K_UP || k == K_DOWN) {
    int to = P.panIdx + (k == K_DOWN ? 1 : -1);
    if (to < 0 || to >= pan_rows()) { nudge_start(&P.nudge, k); return; }
    P.panIdx = to; pan_glide(0);
  } else if (k == K_LEFT || k == K_RIGHT) {
    int to = k == K_RIGHT ? P.epS + P.epN : P.epS - 1;
    if (P.pan != PAN_EPS || to < 0 || to >= P.p.neps) { nudge_start(&P.nudge, k); return; }
    pan_season(to); P.panIdx = pan_on();
    if (P.panIdx < 0 || P.panIdx >= P.epN) P.panIdx = 0;
    tween_set(&P.panY, 0); pan_glide(1);
  }
}

static void act(const char *id) {
  if (!strcmp(id, "pp")) toggle();
  else if (!strcmp(id, "nxt")) go_next();
  else if (!strcmp(id, "beg")) from_start();
  else if (!strcmp(id, "subs")) pan_open(PAN_SUBS);
  else if (!strcmp(id, "aud")) pan_open(PAN_AUDIO);
  else if (!strcmp(id, "qual")) pan_open(PAN_QUAL);
  else if (!strcmp(id, "eps")) pan_open(PAN_EPS);
  arm_hide();
}

static void enter(const void *params) {
  if (!params) return;
  P.p = *(const PlayerParams *)params;
  { int back = atoi(store_get("resumeBack", "0")); if (back > 0 && P.p.src.start > back) P.p.src.start -= back; } /* (picked up a little earlier, where Settings asks for it) */
  /* the source's strings belong to the caller: kept here for the load */
  snprintf(P.manifest, sizeof P.manifest, "%s", P.p.src.manifest ? P.p.src.manifest : "");
  snprintf(P.license, sizeof P.license, "%s", P.p.src.license ? P.p.src.license : "");
  snprintf(P.headers, sizeof P.headers, "%s", P.p.src.headers ? P.p.src.headers : "");
  P.seekT = -1; P.rep = 0;
  P.nspans = 0; P.spanFrom = -1; P.savedAt = P.p.src.start; P.saveSoon = 0; P.told[0] = 0;
  P.next = NEXT_NONE; P.stay = 0; P.ended = P.hold = 0; P.prIdx = 1;
  P.osd = 1; P.row = 1; P.bIdx = 0; P.skm = 0; arm_hide(); P.focSeen = 0; P.tip[0] = 0;
  Tween *on[] = { &P.dim, &P.dimT, &P.ttlA, &P.barA, &P.btnA, &P.topR, &P.focA };
  for (size_t i = 0; i < sizeof on / sizeof *on; i++) tween_set(on[i], 1);
  Tween *off[] = { &P.barY, &P.btnY, &P.knA, &P.skA, &P.bufA, &P.pzA, &P.tipA, &P.prA, &P.panA, &P.inA, &P.styA };
  for (size_t i = 0; i < sizeof off / sizeof *off; i++) tween_set(off[i], 0);
  tween_set(&P.prB, 440); tween_set(&P.subB, 440);
  P.pan = P.panShown = PAN_NONE; P.sty = -1; substyle_reset_delay(); P.introOff = P.introBy = 0; P.introT = 0; P.tr = (VidTracks){ .sub = -1 };
  build_btns();
  load(P.p.src.start);
}
static void leave(void) {
  span_close(video_time());
  save(app_quitting()); /* the app closing: sent before it goes */
  video_unload();
}

static int key(int k) {
  VidState st = video_state();
  if (st == VID_ERROR) { if (k == K_OK) { app_back(); return 1; } return 0; }
  if (st == VID_LOADING && video_duration() <= 0) return 0; /* opening: only Back, which leaves */
  if (P.sty >= 0 && (k == K_PLAY || k == K_PAUSE || k == K_PLAYPAUSE)) { if (k == K_PLAYPAUSE || (k == K_PLAY) == paused()) toggle(); return 1; }
  if (k == K_PLAY) { if (paused()) video_play(); show_osd(); return 1; }
  if (k == K_PAUSE) { if (!paused()) toggle(); show_osd(); return 1; }
  if (k == K_PLAYPAUSE) { toggle(); show_osd(); return 1; }
  if (k == K_REW) { seek_by(-1); return 1; }
  if (k == K_FF) { seek_by(1); return 1; }
  if (P.sty >= 0) { sty_key(k); return 1; }
  if (P.pan) { pan_key(k); return 1; }
  int intro = !offered() && intro_offered();
  if (k == K_BACK) {
    if (intro && (!P.osd || P.introT > 0)) { P.introOff = P.introBy = 1; return 1; }
    if (P.next == NEXT_COUNTING) { P.next = NEXT_HELD; P.stay = 1; return 1; } /* the count stops; the offer stays */
    if (P.seekT >= 0) { cancel_seek(); return 1; }
    if (P.next == NEXT_HELD && !P.osd) { P.next = NEXT_OFF; return 1; } /* then the offer goes */
    if (P.osd && (st == VID_PLAYING || st == VID_LOADING)) { hide_osd(); return 1; }
    return 0;
  }
  if (st == VID_ENDED && k == K_OK && P.seekT < 0 && P.next != NEXT_ASKED && !offer_keys() && (!P.osd || P.row == 1 || !P.bIdx)) { app_back(); return 1; }
  if (offer_keys() && P.seekT < 0) {
    if (k == K_LEFT) { if (P.prIdx > 0) P.prIdx--; else nudge_start(&P.nudge, k); }
    else if (k == K_RIGHT) { if (P.prIdx < 1) P.prIdx++; else nudge_start(&P.nudge, k); }
    else if (k == K_OK) prompt_go();
    else if (k == K_UP || k == K_DOWN) show_osd();
    return 1;
  }
  if (!P.osd) {
    if (k == K_OK && intro) { skip_intro(); return 1; }
    if (k == K_OK) { if (P.seekT >= 0) commit_seek(); else { toggle(); show_osd(); } return 1; }
    if (k == K_LEFT) { seek_by(-1); return 1; }
    if (k == K_RIGHT) { seek_by(1); return 1; }
    if (k == K_UP || k == K_DOWN) { if (P.seekT >= 0) commit_seek(); show_osd(); return 1; }
    return 0;
  }
  arm_hide();
  if (P.row == 1) {
    if (k == K_LEFT) seek_by(-1);
    else if (k == K_RIGHT) seek_by(1);
    else if (k == K_OK) { if (P.seekT >= 0) commit_seek(); else toggle(); }
    else if (k == K_DOWN) { if (P.seekT >= 0) commit_seek(); P.row = 0; }
    else if (k == K_UP) nudge_start(&P.nudge, k);
    return 1;
  }
  if ((k == K_LEFT && P.bIdx == 0) || (k == K_RIGHT && P.bIdx == P.nbtn - 1)) nudge_start(&P.nudge, k);
  else if (k == K_LEFT) P.bIdx--;
  else if (k == K_RIGHT) P.bIdx++;
  else if (k == K_UP) P.row = 1;
  else if (k == K_DOWN) hide_osd();
  else if (k == K_OK) act(P.btns[P.bIdx].id);
  return 1;
}

static void css(void) {
  int osd = P.osd, pz = paused(), skm = P.skm && !osd, sk = P.seekT >= 0;
  tween_to(&P.ttlA, osd ? 1 : 0, osd ? .42f : .2f, EASE_WEB);
  if (osd) { tween_to(&P.barA, 1, .36f, EASE_CSS_EASE); tween_to(&P.barY, 0, .36f, EASE_WEB); tween_to(&P.btnA, 1, .36f, EASE_CSS_EASE); tween_to(&P.btnY, 0, .36f, EASE_WEB); }
  else { tween_to(&P.barA, skm ? 1 : 0, .2f, EASE_CSS_EASE); tween_to(&P.barY, skm ? 0 : 18, .2f, EASE_CSS_EASE); tween_to(&P.btnA, 0, .2f, EASE_CSS_EASE); tween_to(&P.btnY, 24, .2f, EASE_CSS_EASE); }
  tween_to(&P.topR, osd ? 1 : 0, .3f, EASE_CSS_EASE);
  tween_to(&P.dim, osd || pz ? 1 : skm ? .6f : 0, .3f, EASE_CSS_EASE);
  tween_to(&P.dimT, osd || pz ? 1 : 0, .3f, EASE_CSS_EASE);
  tween_to(&P.pzA, pz ? 1 : 0, .3f, EASE_CSS_EASE);
  tween_to(&P.bufA, waiting() ? 1 : 0, .2f, EASE_CSS_EASE);
  tween_to(&P.skA, sk ? 1 : 0, .16f, EASE_CSS_EASE);
  tween_to(&P.knA, (osd && P.row == 1) || sk ? 1 : 0, .15f, EASE_CSS_EASE);
  tween_to(&P.prA, offered() ? 1 : 0, .3f, EASE_CSS_EASE);
  tween_to(&P.prB, osd ? 440 : 104, .3f, EASE_CSS_EASE);
  int intro = !offered() && intro_offered();
  tween_to(&P.inA, intro ? 1 : 0, .3f, EASE_CSS_EASE);
  tween_to(&P.panA, P.pan ? 1 : 0, .24f, EASE_WEB);
  tween_to(&P.styA, P.sty >= 0 ? 1 : 0, .24f, EASE_WEB);
  float rest = substyle_rest(); /* the chosen height, never under the controls or an offer */
  tween_to(&P.subB, P.sty >= 0 ? rest : osd ? fmaxf(offered() || intro ? 536 : 440, rest) : skm || offered() || intro ? fmaxf(200, rest) : rest, P.sty >= 0 ? .16f : .3f, EASE_CSS_EASE);
}
static void tick(float dt) {
  P.dt = dt;
  Tween *all[] = { &P.dim, &P.dimT, &P.ttlA, &P.barA, &P.barY, &P.btnA, &P.btnY, &P.topR, &P.knA, &P.skA, &P.bufA, &P.pzA,
                   &P.focX, &P.focY, &P.focW, &P.focH, &P.focA, &P.tipA, &P.prA, &P.prB,
                   &P.panA, &P.panY, &P.panHl, &P.inA, &P.subB, &P.styA };
  for (size_t i = 0; i < sizeof all / sizeof *all; i++) tween_tick(all[i], dt);
  for (int i = 0; i < P.nbtn; i++) tween_tick(&P.btns[i].dx, dt);
  nudge_tick(&P.nudge, dt);
  VidState st = video_state();
  if (st == VID_PLAYING || st == VID_PAUSED) { P.shown = 1; P.hold = 0; }
  if (!waiting() || video_waiting_cdm()) P.waitAt = 0; else if (P.waitAt <= 0) P.waitAt = now_();
  VidTracks had = P.tr;
  video_tracks(&P.tr);
  if (P.tr.nsubs != had.nsubs || P.tr.naudio != had.naudio) build_btns();
  if (P.tr.audioFailed > had.audioFailed) app_toast(tr("The audio could not be changed"));
  if (P.tr.subFailed > had.subFailed) app_toast(tr("The subtitles could not be loaded"));
  if (strcmp(P.told, P.p.w.episodeId) && cavea_untracked(P.p.w.episodeId)) {
    snprintf(P.told, sizeof P.told, "%s", P.p.w.episodeId);
    app_toast_for(tr("Cavea won't save your progress: this was removed from your watch history"), 8);
  }
  if (P.seekT >= 0 && now_() >= P.commitAt) commit_seek();
  if (!intro_is("auto") || P.introBy || offered() || !intro_offered()) { if (!P.introOff || P.inA.v < 0.01f) P.introT = 0; } /* (full until it is gone) */
  else if (!P.pan && P.sty < 0 && (P.introT += dt) >= INTRO_SECS) skip_intro();
  if (st != VID_ENDED) P.ended = 0;
  if (st == VID_PLAYING && P.seekT < 0) {
    double t = video_time();
    if (P.spanFrom < 0) P.spanFrom = t;
    if (P.saveSoon || t - P.savedAt >= SAVE_EVERY || t < P.savedAt - SAVE_EVERY) save(0);
    if (P.next == NEXT_NONE && t >= next_from()) offer_next();
  }
  if (st == VID_ENDED && !P.ended) {
    P.ended = 1;
    span_close(video_duration()); save(0);
    P.left = fmin(P.left, next_secs()); /* (sought to the end while counting) */
  }
  if (st == VID_ENDED && (P.next == NEXT_NONE || (P.next == NEXT_HELD && !P.stay && may_count()))) offer_next(); /* never on to the next one without a count */
  if (P.next == NEXT_COUNTING && (st == VID_ENDED || (st == VID_PLAYING && !waiting() && P.seekT < 0)) && (P.left -= dt) <= 0) go_next();
  /* the controls stay while paused, or at the end with no offer left; else they go 5 s after the last key */
  if (st == VID_PAUSED || (st == VID_ENDED && P.next != NEXT_COUNTING && P.next != NEXT_HELD)) { if (!P.osd && P.sty < 0) show_osd(); arm_hide(); }
  else if (P.pan) arm_hide();
  else if (P.osd && now_() >= P.hideAt && P.seekT < 0) hide_osd();
  css(); foc_update();
}

/* ---- drawing ---- */
static void ring_spin(float cx, float cy, float a) { /* waiting: a quarter of the ring turning */
  gfx_opacity_push(a);
  gfx_ring(cx - 40, cy - 40, 80, 80, 40, 5, WHITE_A(36));
  float ph = (float)fmod(now_() / 0.9, 1.0) * 6.2832f;
  for (int i = 0; i <= 20; i++) { float an = ph - 2.356f + 1.5708f * i / 20; gfx_circle(cx + cosf(an) * 37.5f, cy + sinf(an) * 37.5f, 2.5f, ACC2 | 0xff000000u); }
  gfx_opacity_pop();
}
static void draw_wait(float y, double after) { /* under the ring: a slow connection, once it has turned that long */
  float a = P.waitAt > 0 && !video_waiting_cdm() ? clampf((float)((now_() - P.waitAt - after) / 0.3), 0, 1) : 0;
  if (a > 0) text_draw(tr(quality() < q_rows((int[MAX_Q]){ 0 }) ? "Slow connection. If this keeps happening, choose a lower quality" : "Slow connection"), SB_W / 2, y, 25, 500, WHITE_A((int)(190 * a)), 0, 1400, ALIGN_CENTER);
}
void player_bar(double t, double d, double loaded, double credits, int f, float knob, const char *seek, float seekA) {
  float L25 = text_line_height(25), top = ROW_TOP - 30 - L25, cy = top + L25 / 2, p = clampf(d > 0 ? (float)(t / d) : 0, 0, 1);
  char c1[16], r[16], c2[20]; ui_fmt_time(t, c1, sizeof c1); ui_fmt_time(d - t, r, sizeof r); snprintf(c2, sizeof c2, "-%s", r);
  float th = f ? 10 : 6, tx = BX + 132 + 20, tw = SB_W - 2 * BX - 2 * (132 + 20), ty = cy - th / 2;
  text_draw(c1, BX, top, 25, 600, WHITE_A(255), 0, 0, ALIGN_LEFT);
  if (d > 0) text_draw(c2, SB_W - BX, top, 25, 600, WHITE_A(184), 0, 0, ALIGN_RIGHT);
  gfx_rrect(tx, ty, tw, th, 3, WHITE_A(51));
  if (d > 0 && credits > 0 && credits < d) { float a = (float)(credits / d); gfx_rrect(tx + tw * a, ty, tw * (1 - a), th, 3, WHITE_A(90)); }
  if (d > 0 && loaded > t) gfx_rrect(tx, ty, tw * clampf((float)(loaded / d), 0, 1), th, 3, WHITE_A(120));
  gfx_rrect_h(tx, ty, tw * p, th, 3, ACC | 0xff000000u, ACC2 | 0xff000000u);
  float kx = tx + roundf(tw * p);
  if (knob > 0.001f) { gfx_opacity_push(knob); gfx_circle(kx, cy, f ? 15 : 9, WHITE_A(255)); gfx_opacity_pop(); }
  if (seekA > 0.001f && seek[0]) { /* how far the seek goes, in a pill rising from the knob */
    float pw = text_width(seek, 25, 600, 0) + 32, ph = 12 + L25, pb = ty + th - 34, s = .88f + .12f * seekA;
    gfx_opacity_push(seekA); gfx_scale_push(s, s, kx, pb);
    gfx_rrect(kx - pw / 2, pb - ph, pw, ph, 20, RGBA(18, 15, 26, 199)); gfx_ring(kx - pw / 2, pb - ph, pw, ph, 20, 1, WHITE_A(31));
    text_draw(seek, kx, pb - ph + 6, 25, 600, WHITE_A(240), 0, 0, ALIGN_CENTER);
    gfx_scale_pop(); gfx_opacity_pop();
  }
}
void player_clock(double left) {
  char c[16], e[16], s[64]; time_t now = time(NULL); ui_clock(now, c, sizeof c);
  text_draw(c, SB_W - 64, 46, 38, 700, WHITE_A(255), 0, 0, ALIGN_RIGHT);
  if (left <= 0 || !strcmp(store_get("endsAt", "true"), "false")) return;
  ui_clock(now + (time_t)left, e, sizeof e); snprintf(s, sizeof s, tr("ENDS AT %s"), e);
  text_draw(s, SB_W - 64, 46 + text_line_height(38) + 10, 20, 600, WHITE_A(178), 1.6f, 0, ALIGN_RIGHT);
}
/* an offer at the bottom right: the one focused lit in the accent as everywhere, the other glass; fill: the count, shaded from its left */
float player_pill_w(const char *lb, const char *ic) { return text_width(lb, 26, 700, 0) + 56 + (ic ? 42 : 0); }
void player_pill(const char *lb, const char *ic, float x, float y, int f, float fill) {
  float w = player_pill_w(lb, ic), r = PR_H / 2;
  if (f) lglass_accent(x, y, w, PR_H, r, 1);
  else lglass_shell(x, y, w, PR_H, r, RGBA(16, 16, 24, 120), 1);
  if (fill > 0) { gfx_clip_push(x, y, w * fill, PR_H); gfx_rrect(x, y, w, PR_H, r, f ? BLACK_A(64) : WHITE_A(46)); gfx_clip_pop(); }
  uint32_t fg = f ? ACC_FG : WHITE_A(200);
  float tx = x + 28;
  if (ic) { icon_draw(ic, tx, y + (PR_H - 30) / 2, 30, fg); tx += 42; }
  text_draw(lb, tx, y + (PR_H - text_line_height(26)) / 2, 26, 700, fg, 0, 0, ALIGN_LEFT);
}
static void draw_prompt(void) {
  float rm = 72 + 40 * fminf(1, fmaxf(0, (440 - P.prB.v) / 336)), y = SB_H - P.prB.v - PR_H, x = SB_W - rm;
  if (P.inA.v > 0.001f) {
    gfx_opacity_push(P.inA.v); gfx_offset_push(0, 20 * (1 - P.inA.v));
    player_pill(tr("Skip intro"), "p_skip", x - player_pill_w(tr("Skip intro"), "p_skip"), y, !P.osd, fminf(P.introT / INTRO_SECS, 1));
    gfx_offset_pop(); gfx_opacity_pop();
  }
  if (P.prA.v <= 0.001f) return;
  float a = P.prA.v;
  int focus = !P.osd && P.next != NEXT_ASKED;
  char nl[128];
  if (P.next == NEXT_ASKED) snprintf(nl, sizeof nl, tr("Opening %s"), P.opening);
  else if (P.next == NEXT_COUNTING) snprintf(nl, sizeof nl, tr("Next: %s in %d"), P.p.next, (int)ceil(P.left));
  else snprintf(nl, sizeof nl, tr("Next: %s"), P.p.next);
  float k = P.next == NEXT_COUNTING ? clampf((float)(1 - P.left / P.count), 0, 1) : 0;
  gfx_opacity_push(a); gfx_offset_push(focus ? nudge_x(&P.nudge) : 0, 20 * (1 - a));
  x -= player_pill_w(nl, "p_next");
  player_pill(nl, "p_next", x, y, focus && P.prIdx == 1, 0.5f - 0.5f * cosf(k * 3.14159f));
  const char *no = P.p.w.creditsStart > 0 ? tr("Watch credits") : tr("Cancel");
  if (P.next != NEXT_ASKED) player_pill(no, "back", x - 16 - player_pill_w(no, "back"), y, focus && P.prIdx == 0, 0);
  gfx_offset_pop(); gfx_opacity_pop();
}
static void draw_subs(void) {
  char buf[1024];
  video_sub_text(buf, sizeof buf, substyle_delay());
  if (buf[0]) { substyle_lines(buf, P.subB.v, 1); return; }
  if (P.styA.v <= 0.001f) return;
  snprintf(buf, sizeof buf, tr("Subtitles appear here")); /* none due: a sample of the style being set */
  substyle_lines(buf, P.subB.v, P.styA.v * 0.9f);
}
static void draw_ep_row(int i, float x, float y, float w, int f) {
  const CvEpisode *e = &P.p.eps[P.epS + i];
  float tx = x + 12 + 160 + 22, tw = w - (tx - x) - 20; CvLock lock = cavea_lock(e);
  char a[200], b[64] = "", t[24]; uint32_t fg = f ? ACC_FG : WHITE_A(e->soon ? 120 : 255), dim = f ? col_alpha(ACC_FG, 0.8f) : WHITE_A(165);
  ui_card(e->thumb, x + 12, y + 12, 160, 90, 10, 0, e->soon ? 0.5f : 1);
  if (e->progress > 0) ui_progress(x + 12, y + 12, 160, 90, e->progress);
  snprintf(a, sizeof a, "%d.  %s", e->episode, e->name);
  if (P.epS + i == P.p.ep) snprintf(b, sizeof b, tr("Playing now"));
  else if (e->soon) snprintf(b, sizeof b, tr("Not out yet"));
  else if (lock) snprintf(b, sizeof b, "%s", tr(lock == CV_BUY ? "Buy" : "Subscription"));
  else if (cavea_finished(e)) snprintf(b, sizeof b, tr("Watched"));
  else if (cavea_left(e) > 0) { ui_fmt_time(cavea_left(e), t, sizeof t); snprintf(b, sizeof b, tr("%s left"), t); }
  text_draw(a, tx, y + 22, 27, 700, fg, 0, tw, ALIGN_LEFT);
  text_draw(b, tx, y + 62, 23, 500, P.epS + i == P.p.ep && !f ? ACC3 | 0xff000000u : dim, 0, tw, ALIGN_LEFT);
}
static void draw_panel(void) {
  if (P.panA.v <= 0.001f) return;
  SbRect b = pan_box();
  int eps = P.panShown == PAN_EPS, n = pan_rows();
  int on = eps ? -1 : pan_on();
  float rh = eps ? EP_H : LANG_H, ly = b.y + PAN_HEAD, lh = b.h - PAN_HEAD - PAN_PAD, rx = b.x + PAN_PAD, rw = b.w - 2 * PAN_PAD;
  gfx_opacity_push(P.panA.v); gfx_offset_push(40 * (1 - P.panA.v), 0);
  gfx_shadow(b.x, b.y + 10, b.w, b.h, 28, 40, BLACK_A(140));
  gfx_rrect(b.x, b.y, b.w, b.h, 28, RGBA(21, 18, 30, 251)); gfx_ring(b.x, b.y, b.w, b.h, 28, 1, WHITE_A(28));
  const char *head = P.panShown == PAN_SUBS ? tr("Subtitles") : eps ? tr("Episodes") : P.panShown == PAN_QUAL ? tr("Quality") : tr("Audio");
  float hy = b.y + 30;
  text_draw(head, b.x + 40, hy, 34, 700, WHITE_A(255), 0, 0, ALIGN_LEFT);
  if (eps && P.p.eps[0].season != P.p.eps[P.p.neps - 1].season) { /* ‹ Season 2 ›, its arrows lit where there is another */
    char se[48]; snprintf(se, sizeof se, tr("Season %d"), P.p.eps[P.epS].season);
    float R = b.x + b.w - 40, w = text_width(se, 26, 600, 0);
    text_draw("›", R, hy + 2, 32, 700, WHITE_A(P.epS + P.epN < P.p.neps ? 255 : 60), 0, 0, ALIGN_RIGHT);
    text_draw(se, R - 30, hy + 6, 26, 600, WHITE_A(220), 0, 0, ALIGN_RIGHT);
    text_draw("‹", R - 30 - w - 18, hy + 2, 32, 700, WHITE_A(P.epS > 0 ? 255 : 60), 0, 0, ALIGN_RIGHT);
  }
  gfx_clip_push(b.x, ly, b.w, lh);
  gfx_offset_push(P.pan ? nudge_x(&P.nudge) : 0, -P.panY.v + (P.pan ? nudge_y(&P.nudge) : 0));
  lglass_accent(rx, ly + P.panHl.v + 2, rw, rh - 4, eps ? 18 : 20, 1);
  for (int i = 0; i < n; i++) {
    float y = ly + i * rh; int f = i == P.panIdx;
    if (y + rh < ly + P.panY.v || y > ly + P.panY.v + lh) continue;
    if (eps) { draw_ep_row(i, rx, y, rw, f); continue; }
    const char *lb = P.panShown == PAN_AUDIO ? ui_lang_name(P.tr.audioLang[i]) : P.panShown == PAN_QUAL ? q_label(i) : i ? ui_lang_name(P.tr.subLang[i - 1]) : tr("Off");
    uint32_t fg = f ? ACC_FG : WHITE_A(255);
    if (P.panShown == PAN_SUBS && i >= pan_langs()) {
      int k = i - pan_langs(); float vw = substyle_value(k, rx + rw - 24, y + rh / 2, f ? ACC_FG : ACC3 | 0xff000000u);
      if (!k) gfx_rect(rx + 20, y - 1, rw - 40, 2, WHITE_A(28));
      text_draw(substyle_name(k), rx + 24, y + (rh - text_line_height(28)) / 2, 28, 600, fg, 0, rw - 72 - vw, ALIGN_LEFT);
      continue;
    }
    if (i == on) icon_draw("check", rx + 20, y + (rh - 32) / 2, 32, fg);
    if (i == on && !i && P.panShown == PAN_QUAL && video_height()) { /* what Auto comes to now */
      char now[16]; snprintf(now, sizeof now, "%dp", video_height());
      text_draw(now, rx + rw - 24, y + (rh - text_line_height(24)) / 2, 24, 600, f ? col_alpha(ACC_FG, 0.8f) : WHITE_A(165), 0, 0, ALIGN_RIGHT);
    }
    text_draw(lb, rx + 68, y + (rh - text_line_height(28)) / 2, 28, 600, fg, 0, rw - 88, ALIGN_LEFT);
  }
  gfx_offset_pop(); gfx_clip_pop();
  gfx_offset_pop(); gfx_opacity_pop();
}
static void draw(void) {
  VidState st = video_state();
  float W = SB_W, H = SB_H, L25 = text_line_height(25), barTop = ROW_TOP - 30 - L25, ttlBot = barTop - 32;
  if (st == VID_ERROR) {
    gfx_rect(0, 0, W, H, BLACK_A(255));
    text_draw(tr("This episode could not be played"), W / 2, H / 2 - 60, 40, 700, WHITE_A(255), 0, 1600, ALIGN_CENTER);
    text_draw(tr(video_error()), W / 2, H / 2, 28, 500, WHITE_A(170), 0, 1600, ALIGN_CENTER);
    ui_button(tr("Back"), NULL, W / 2 - ui_button_w(tr("Back"), NULL) / 2, H / 2 + 70, 64, 1);
    return;
  }
  if (st == VID_IDLE || (st == VID_LOADING && video_duration() <= 0)) { /* opening: the dark, the ring and the name */
    gfx_rect(0, 0, W, H, BLACK_A(255));
    ring_spin(W / 2, H / 2 - 22, 1);
    text_draw(P.p.title, W / 2, H / 2 + 50, 30, 700, WHITE_A(220), 0, 1400, ALIGN_CENTER);
    if (video_waiting_cdm())
      text_draw(tr("The TV's copy protection is still starting. This can take a few minutes."), W / 2, H / 2 + 110, 26, 500, WHITE_A(170), 0, 1400, ALIGN_CENTER);
    draw_wait(H / 2 + 110, SLOW_OPEN);
    return;
  }
#ifdef SB_MAC
  { extern void video_mac_hole(float, float, float, float, float, float); video_mac_hole(0, 0, W, H, 0, 1); } /* the preview's stand-in for the picture */
#endif
  { float t = (float)app_now(); lglass_light(0.018f * sinf(t * 0.157f) + 0.012f * sinf(t * 0.263f + 1.3f) + 0.008f * sinf(t * 0.411f + 4.1f)); } /* the light on the glass wandering a little */
  /* the shades: the bottom for the controls, the top for the clock, more when paused */
  if (P.dim.v > 0.001f) {
    gfx_opacity_push(P.dim.v);
    gfx_rrect_v(0, H * 0.44f, W, H * 0.56f * 0.54f, 0, BLACK_A(0), BLACK_A(140));
    gfx_rrect_v(0, H * 0.44f + H * 0.56f * 0.54f, W, H * 0.56f * 0.46f, 0, BLACK_A(140), BLACK_A(224));
    gfx_opacity_pop();
  }
  if (P.dimT.v > 0.001f) { gfx_opacity_push(P.dimT.v); gfx_rrect_v(0, 0, W, 240, 0, BLACK_A(140), BLACK_A(0)); gfx_opacity_pop(); }
  if (P.pzA.v > 0.001f) gfx_rect(0, 0, W, H, BLACK_A((int)(70 * P.pzA.v)));
  if (P.bufA.v > 0.001f) { ring_spin(W / 2, H / 2 - 22, P.bufA.v); draw_wait(H / 2 + 44, P.shown ? SLOW_AFTER : SLOW_OPEN); }
  draw_subs();
  /* top right: the clock, and when it ends */
  if (P.topR.v > 0.001f) {
    gfx_opacity_push(P.topR.v);
    player_clock(video_duration() > 0 ? video_duration() - video_time() : 0);
    gfx_opacity_pop();
  }
  /* bottom left: the title, S:E and the episode's name; "Paused" over it */
  if (P.ttlA.v > 0.001f) {
    gfx_opacity_push(P.ttlA.v); gfx_offset_push(-30 * (1 - P.ttlA.v), 0);
    float L30 = text_line_height(30), y = ttlBot, seTop = 0;
    int hasSe = P.p.sub[0] != 0;
    if (hasSe) { seTop = y - 36; y = seTop - 18; }
    int nl = text_wrap_count(P.p.title, 1100, 2, 60, 800, -1);
    float top = y - (nl > 0 ? nl : 1) * 60 * 1.05f;
    if (P.pzA.v > 0.001f) text_draw(tr("PAUSED"), BX, top - 40, 24, 700, WHITE_A((int)(199 * P.pzA.v)), 6, 0, ALIGN_LEFT);
    text_draw_wrapped(P.p.title, BX, top, 1100, 2, 60, 800, WHITE_A(255), -1, ALIGN_LEFT, 60 * 1.05f);
    if (hasSe) {
      float ty = seTop + (36 - L30) / 2, w = text_draw(P.p.sub, BX, ty, 30, 800, WHITE_A(255), 0.5f, 0, ALIGN_LEFT);
      if (P.p.epName[0]) {
        gfx_circle(BX + w + 16 + 3.5f, seTop + 18, 3.5f, ACC2 | 0xff000000u);
        text_draw(P.p.epName, BX + w + 16 + 7 + 16, ty, 30, 700, WHITE_A(255), 0, 1000, ALIGN_LEFT);
      }
    }
    gfx_offset_pop(); gfx_opacity_pop();
  }
  if (P.barA.v > 0.001f) {
    gfx_opacity_push(P.barA.v); gfx_offset_push(P.osd && P.row == 1 ? nudge_x(&P.nudge) : 0, P.barY.v);
    player_bar(P.seekT >= 0 ? P.seekT : video_time(), video_duration(), video_loaded(), P.p.w.creditsStart, (P.osd && P.row == 1) || P.seekT >= 0, P.knA.v, P.seekTxt, P.skA.v);
    gfx_offset_pop(); gfx_opacity_pop();
  }
  /* the buttons: one accent pill slides under the focused one and its name fades in */
  if (P.btnA.v > 0.001f) {
    gfx_opacity_push(P.btnA.v); gfx_offset_push(P.osd && P.row == 0 ? nudge_x(&P.nudge) : 0, P.btnY.v);
    int fi = P.osd && P.row == 0 ? P.bIdx : -1;
    lglass_stretch(&P.sv, &P.lx, P.focX.v, P.dt);
    if (P.focA.v > 0.001f) {
      float w0 = P.focW.v, h0 = P.focH.v, sw = w0 * (1 + 0.16f * P.sv), sh = h0 * (1 - 0.08f * P.sv);
      lglass_accent(P.focX.v + w0 / 2 - sw / 2, P.focY.v + h0 / 2 - sh / 2, sw, sh, sh / 2, P.focA.v);
    }
    if (P.tipA.v > 0.001f && P.tip[0]) {
      float ta = P.tipA.v * clampf((float)((now_() - P.tipAt - .08) / .3), 0, 1), ks = P.focH.v / 76.f;
      text_draw(P.tip, P.focX.v + 70 * ks, P.focY.v + 38 * ks - text_line_height(24) / 2.0f, 24, 700, col_alpha(ACC_FG, ta), 0, 0, ALIGN_LEFT);
    }
    for (int i = 0; i < P.nbtn; i++) {
      Btn *b = &P.btns[i]; float sz = b->w, x = b->x0 + b->dx.v, y = b->y, isz = b->big ? 48 : 34; int f = i == fi;
      if (!f) lglass_shell(x, y, sz, sz, sz / 2, RGBA(16, 16, 24, 90), 0.85f);
      const char *ic = !strcmp(b->id, "pp") ? (paused() ? "p_play" : "p_pause") : b->icon;
      icon_draw(ic, x + sz / 2 - isz / 2, y + sz / 2 - isz / 2, isz, f ? ACC_FG : WHITE_A(255));
    }
    gfx_offset_pop(); gfx_opacity_pop();
  }
  float away = fmaxf(P.panA.v, P.styA.v);
  if (away < 1) { gfx_opacity_push(1 - away); draw_prompt(); gfx_opacity_pop(); }
  draw_panel();
  substyle_card(P.styShown, P.styA.v, nudge_x(&P.nudge), nudge_y(&P.nudge));
  lglass_light(0);
}

static void background(void) {
  if (video_state() == VID_LOADING) video_pause(); /* (taken once it can play) */
  if (video_state() != VID_PLAYING) return;
  video_pause(); span_close(video_time()); save(0);
  if (P.next == NEXT_COUNTING) P.next = NEXT_HELD;
}

void player_next_failed(void) {
  P.next = P.chosen && video_time() < next_from() ? NEXT_NONE : NEXT_OFF; P.chosen = 0;
}

static Screen S = { .enter = enter, .leave = leave, .key = key, .tick = tick, .draw = draw, .background = background };
Screen *player_screen(void) { return &S; }
