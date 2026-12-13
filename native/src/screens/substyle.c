/* SPDX-License-Identifier: GPL-3.0-only */
/* The subtitles' look (see substyle.h), as StremioOrigin's player draws and sets it, with its names in the store. Each
   change shows at once on the lines themselves, or on a sample line when none is due. */
#include "screens/substyle.h"
#include "core/app.h"
#include "core/keys.h"
#include "core/store.h"
#include "core/tr.h"
#include "ui/gfx.h"
#include "ui/glass.h"
#include "ui/icon.h"
#include "ui/text.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define POS_MIN 2
#define POS_MAX 30
#define DELAY_STEP 0.25
#define DELAY_MAX 120
#define MAX_W (SB_W - 160) /* a longer line wraps */
#define MAX_LINES 8
#define CARD_H 120.0f

typedef struct { const char *v, *lb; } Opt;
static const Opt SIZES[] = { { "0", "72%" }, { "1", "80%" }, { "2", "100%" }, { "3", "120%" }, { "4", "140%" }, { "5", "160%" }, { "6", "180%" }, { "7", "200%" }, { "8", "225%" }, { "9", "250%" }, { "10", "300%" } };
/* in text_sub_weight's order: the fonts with Russian and Azerbaijani letters that look apart */
static const Opt FONTS[] = { { "0", "Default" }, { "1", "Roboto" }, { "5", "Montserrat" }, { "10", "Roboto Slab" } };
static const Opt COLORS[] = { { "#ffffff", "White" }, { "#ffe600", "Yellow" }, { "#00e5ff", "Cyan" } };
static const Opt OUTLINES[] = { { "#000000", "Black" }, { "#ffffff", "White" } };
static const Opt BGS[] = { { "0", "None" }, { "1", "Solid" }, { ".6", "Transparent" } };
static const Opt BRIGHTS[] = { { "100", "100%" }, { "80", "80%" }, { "60", "60%" }, { "40", "40%" } };
#define N(a) (int)(sizeof a / sizeof *a)
static const struct { const char *name, *title, *key; const Opt *o; int n, def; } STYLES[SUB_NSTYLES] = {
  [SUB_SIZE] = { "Size", "Subtitle size", "subtitleSize", SIZES, N(SIZES), 2 },
  [SUB_FONT] = { "Font", "Subtitle font", "subsFont", FONTS, N(FONTS), 0 },
  [SUB_COLOR] = { "Colour", "Subtitle colour", "subsColor", COLORS, N(COLORS), 0 },
  [SUB_OUTLINE] = { "Outline", "Subtitle outline", "subsOutlineColor", OUTLINES, N(OUTLINES), 0 },
  [SUB_BG] = { "Background", "Subtitle background", "subsBgStyle", BGS, N(BGS), 0 },
  [SUB_BRIGHT] = { "Brightness", "Subtitle brightness", "subsBright", BRIGHTS, N(BRIGHTS), 0 },
  [SUB_POS] = { "Position", "Subtitle position", "subsPosPct", NULL, 0, 8 },
  [SUB_DELAY] = { "Delay", "Subtitle delay", NULL, NULL, 0, 0 },
};
static double delay, changedAt;

const char *substyle_name(int k) { return tr(STYLES[k].name); }
static int idx(int k) {
  const char *v = store_get(STYLES[k].key, "");
  for (int i = 0; i < STYLES[k].n; i++) if (!strcmp(STYLES[k].o[i].v, v)) return i;
  return STYLES[k].def;
}
int substyle_nopts(int k) { return STYLES[k].n; }
const char *substyle_key_of(int k) { return STYLES[k].key; }
const char *substyle_opt(int k, int i) { return STYLES[k].o[i].v; }
static int font_weight(int i) { return text_sub_weight(600, i); }
int substyle_weight_now(int k) { return k == SUB_FONT ? font_weight(idx(k)) : 700; }
static int pos_pct(void) { int p = atoi(store_get("subsPosPct", "0")); return p >= POS_MIN && p <= POS_MAX ? p : STYLES[SUB_POS].def; }
float substyle_rest(void) { return SB_H * pos_pct() / 100.0f; }
double substyle_delay(void) { return delay; }
void substyle_reset_delay(void) { delay = 0; }
void substyle_text(int k, char *out, size_t cap) {
  if (k == SUB_POS) snprintf(out, cap, "%d%%", pos_pct());
  else if (k == SUB_DELAY) snprintf(out, cap, tr("%s%.2f s"), delay > 0 ? "+" : "", delay);
  else snprintf(out, cap, "%s", tr(STYLES[k].o[idx(k)].lb));
}
float substyle_text_w(int k, int px) {
  if (k == SUB_POS) return text_width("88%", px, 700, 0);
  float m = 0; for (int i = 0; i < STYLES[k].n; i++) m = fmaxf(m, text_width(tr(STYLES[k].o[i].lb), px, k == SUB_FONT ? font_weight(i) : 700, 0));
  return m;
}
static uint32_t hexcol(const char *h) { return 0xff000000u | (unsigned)strtoul(h + 1, NULL, 16); }
/* dimmer is toward black, never see-through: readable over a bright scene */
static uint32_t col_dim(uint32_t c, int pct) {
  return (c & 0xff000000u) | ((c >> 16 & 255) * pct / 100) << 16 | ((c >> 8 & 255) * pct / 100) << 8 | (c & 255) * pct / 100;
}

/* ---- the lines ---- */
static void outlined(const char *t, float x, float y, int px, int weight, uint32_t col, uint32_t ol) {
  static const signed char O[8][2] = { { -2, 0 }, { 2, 0 }, { 0, -2 }, { 0, 2 }, { -1, -1 }, { 1, 1 }, { -1, 1 }, { 1, -1 } };
  float lh = px * 1.35f, dy = (lh - text_line_height(px)) / 2;
  for (int i = 0; i < 8; i++) text_draw_wrapped(t, x + O[i][0], y + dy + O[i][1], MAX_W, MAX_LINES, px, weight, ol, 0, ALIGN_CENTER, lh);
  text_draw_wrapped(t, x, y + dy, MAX_W, MAX_LINES, px, weight, col, 0, ALIGN_CENTER, lh);
}
void substyle_lines(char *text, float bottom, float a) {
  static struct { unsigned ser; int px, weight; uint32_t col, ol; float bg; } st;
  if (!st.ser || st.ser != store_serial()) {
    st.ser = store_serial(); st.px = 38 * atoi(SIZES[idx(SUB_SIZE)].lb) / 100; st.weight = font_weight(idx(SUB_FONT));
    int bright = atoi(BRIGHTS[idx(SUB_BRIGHT)].v); st.bg = (float)atof(BGS[idx(SUB_BG)].v);
    st.col = col_dim(hexcol(COLORS[idx(SUB_COLOR)].v), bright); st.ol = col_dim(hexcol(OUTLINES[idx(SUB_OUTLINE)].v), bright);
  }
  char *ln[MAX_LINES]; int n = 0, rc[MAX_LINES], rows = 0; float w = 0, lh = st.px * 1.35f;
  for (char *l = strtok(text, "\n"); l && n < MAX_LINES; l = strtok(NULL, "\n")) {
    ln[n] = l; rows += rc[n] = text_wrap_count(l, MAX_W, MAX_LINES, st.px, st.weight, 0); n++;
    w = fmaxf(w, fminf(MAX_W, text_width(l, st.px, st.weight, 0)));
  }
  if (!n) return;
  float y = SB_H - bottom - rows * lh;
  gfx_opacity_push(a);
  if (st.bg > 0) gfx_rrect(SB_W / 2 - w / 2 - 16, y - 2, w + 32, rows * lh + 4, 8, BLACK_A((int)(st.bg * 255)));
  for (int i = 0; i < n; y += rc[i++] * lh) outlined(ln[i], SB_W / 2, y, st.px, st.weight, st.col, st.ol);
  gfx_opacity_pop();
}

/* ---- a value in the panel ---- */
float substyle_value(int k, float right, float cy, unsigned col) {
  const float R = 13;
  if (k == SUB_COLOR || k == SUB_OUTLINE) {
    gfx_circle(right - R, cy, R, hexcol(STYLES[k].o[idx(k)].v));
    gfx_ring(right - 2 * R, cy - R, 2 * R, 2 * R, R, 1.5f, WHITE_A(110));
    return 2 * R;
  }
  char v[48]; substyle_text(k, v, sizeof v);
  int weight = k == SUB_FONT ? font_weight(idx(k)) : 600;
  text_draw(v, right, cy - text_line_height(24) / 2.0f, 24, weight, col, 0, 0, ALIGN_RIGHT);
  return text_width(v, 24, weight, 0);
}

/* ---- the card ---- */
int substyle_room(int k, int d) {
  if (k == SUB_DELAY) return fabs(delay + d * DELAY_STEP) <= DELAY_MAX;
  int v = (k == SUB_POS ? pos_pct() : idx(k)) + d;
  return k == SUB_POS ? v >= POS_MIN && v <= POS_MAX : v >= 0 && v < STYLES[k].n;
}
int substyle_step(int k, int d) {
  char b[16];
  if (!d || !substyle_room(k, d)) return 0;
  if (k == SUB_DELAY) delay += d * DELAY_STEP;
  else if (k == SUB_POS) { snprintf(b, sizeof b, "%d", pos_pct() + d); store_set(STYLES[k].key, b); }
  else store_set(STYLES[k].key, STYLES[k].o[idx(k) + d].v);
  changedAt = app_now();
  return 1;
}
int substyle_key(int k, int key) {
  int vert = k == SUB_POS;
  return substyle_step(k, key == (vert ? K_UP : K_RIGHT) ? 1 : key == (vert ? K_DOWN : K_LEFT) ? -1 : 0);
}
static void key_mark(const char *icon, float x, float cy, int on) {
  gfx_circle(x + 19, cy, 19, WHITE_A(30)); gfx_ring(x, cy - 19, 38, 38, 19, 1.5f, WHITE_A(on ? 90 : 40));
  icon_draw(icon, x + 9, cy - 10, 20, WHITE_A(on ? 235 : 90));
}
/* one choice, in its place in the row */
static float opt_w(int k, int i) {
  return k == SUB_SIZE ? text_width(SIZES[i].lb, 22, 700, 0) + 34 : k == SUB_COLOR || k == SUB_OUTLINE ? 56 : k == SUB_FONT ? 104 : 96;
}
static void opt_draw(int k, int i, float x, float cy, float w, int on) {
  const float H = 58; float cx = x + w / 2, y = cy - H / 2;
  if (k == SUB_SIZE) {
    if (on) lglass_accent(x, y, w, H, H / 2, 1); else gfx_rrect(x, y, w, H, H / 2, WHITE_A(22));
    text_draw(SIZES[i].lb, cx, cy - text_line_height(22) / 2.0f, 22, 700, on ? ACC_FG : WHITE_A(225), 0, 0, ALIGN_CENTER);
    return;
  }
  if (k == SUB_COLOR || k == SUB_OUTLINE) {
    const float R = 22; uint32_t c = hexcol(STYLES[k].o[i].v);
    if (on) gfx_ring_out(cx - R - 5, cy - R - 5, 2 * R + 10, 2 * R + 10, R + 5, 3, ACC2);
    gfx_circle(cx, cy, R, c); gfx_ring(cx - R, cy - R, 2 * R, 2 * R, R, 1.5f, WHITE_A(90));
    if (on) icon_draw("check", cx - 11, cy - 11, 22, (c & 0xff00) > 0x8000 ? RGB(20, 18, 28) : WHITE_A(255));
    return;
  }
  /* "Aa" over a scene: a dark one, where brightness is told; a light one, where a background is */
  if (k == SUB_BG) gfx_rrect_v(x, y, w, H, 14, RGB(120, 128, 150), RGB(60, 64, 82)); else gfx_rrect_v(x, y, w, H, 14, RGB(46, 48, 60), RGB(14, 14, 20));
  if (k == SUB_FONT) text_draw("Aa", cx, cy - text_line_height(28) / 2.0f, 28, font_weight(i), WHITE_A(240), 0, 0, ALIGN_CENTER);
  else {
    int br = atoi(BRIGHTS[k == SUB_BRIGHT ? i : idx(SUB_BRIGHT)].v); float bg = k == SUB_BG ? (float)atof(BGS[i].v) : 0, tw = text_width("Aa", 26, 600, 0);
    if (bg > 0) gfx_rrect(cx - tw / 2 - 10, cy - 18, tw + 20, 36, 7, BLACK_A((int)(bg * 255)));
    outlined("Aa", cx, cy - 26 * 1.35f / 2, 26, 600, col_dim(hexcol(COLORS[idx(SUB_COLOR)].v), br), col_dim(hexcol(OUTLINES[idx(SUB_OUTLINE)].v), br));
  }
  if (on) gfx_ring_out(x, y, w, H, 14, 3, ACC2); else gfx_ring(x, y, w, H, 14, 1, WHITE_A(40));
}
/* [ value, what it is ]  [ the choices, the one in use lit ]  |  [ Done ] */
void substyle_card(int k, float a, float nx, float ny) {
  if (a <= 0.004f) return;
  const float B = 76, G = 12, VW = 250; const char *hint[2] = { tr("Higher"), tr("Lower") };
  int n = STYLES[k].n, cur = n ? idx(k) : 0;
  float mid = 0, dw = text_width(tr("Done"), 26, 700, 0) + 64, hw = 48 + fmaxf(text_width(hint[0], 22, 600, 0), text_width(hint[1], 22, 600, 0));
  for (int i = 0; i < n; i++) mid += opt_w(k, i) + (i ? G : 0);
  if (k == SUB_POS) mid = hw;
  if (k == SUB_DELAY) mid = 2 * 38 + 24;
  float w = 28 + VW + 24 + mid + 28 + 2 + 28 + dw + 28, x = SB_W / 2 - w / 2, y = 44 - 24 * (1 - a), cy = y + CARD_H / 2;
  gfx_opacity_push(a); gfx_offset_push(nx, ny);
  gfx_shadow(x, y + 14, w, CARD_H, 30, 40, BLACK_A(110)); gfx_rrect(x, y, w, CARD_H, 30, RGBA(18, 16, 28, 222));
  gfx_rrect_v(x, y, w, CARD_H, 30, WHITE_A(18), WHITE_A(4)); gfx_ring(x, y, w, CARD_H, 30, 1, WHITE_A(36));
  char v[48]; substyle_text(k, v, sizeof v);
  float lift = 6 * (1 - ease_apply(EASE_OUT, clampf((float)((app_now() - changedAt) / 0.22), 0, 1))), vx = x + 28 + VW / 2;
  text_draw(v, vx, cy - 32 - lift, k == SUB_FONT ? 30 : 36, k == SUB_FONT ? font_weight(cur) : 800, WHITE_A(255), 0, VW, ALIGN_CENTER);
  text_draw(tr(STYLES[k].title), vx, cy + 18, 20, 600, WHITE_A(160), 0.3f, VW, ALIGN_CENTER);
  float ox = x + 28 + VW + 24;
  for (int i = 0; i < n; i++) { float ow = opt_w(k, i); opt_draw(k, i, ox, cy, ow, i == cur); ox += ow + G; }
  if (k == SUB_POS) for (int i = 0; i < 2; i++) {
    float hy = cy + (i ? 22 : -22); int on = i ? pos_pct() > POS_MIN : pos_pct() < POS_MAX;
    key_mark(i ? "k_down" : "k_up", ox, hy, on); text_draw(hint[i], ox + 48, hy - text_line_height(22) / 2.0f, 22, 600, WHITE_A(on ? 235 : 110), 0, 0, ALIGN_LEFT);
  }
  if (k == SUB_DELAY) { key_mark("k_left", ox, cy, 1); key_mark("k_right", ox + 62, cy, 1); }
  float dx = x + w - 28 - dw;
  gfx_rect(dx - 30, cy - 30, 1.5f, 60, WHITE_A(40));
  lglass_accent(dx, cy - B / 2, dw, B, B / 2, 1); text_draw(tr("Done"), dx + dw / 2, cy - text_line_height(26) / 2.0f, 26, 700, ACC_FG, 0, 0, ALIGN_CENTER);
  if (n) { float hy = y + CARD_H + 30; key_mark("k_left", SB_W / 2 - 60, hy, cur > 0); key_mark("k_right", SB_W / 2 + 22, hy, cur < n - 1); }
  gfx_offset_pop(); gfx_opacity_pop();
}
