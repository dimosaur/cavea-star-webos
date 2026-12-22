/* SPDX-License-Identifier: GPL-3.0-only */
#include "screens/common.h"
#include "core/app.h"
#include "core/store.h"
#include "core/keys.h"
#include "core/hit.h"
#include "core/tr.h"
#include "ui/gfx.h"
#include "ui/glass.h"
#include "ui/icon.h"
#include "ui/img.h"
#include "ui/text.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

void ui_card(const char *url, float x, float y, float w, float h, float r, float focus, float alpha) {
  float s = 1 + 0.07f * focus, cw = w * s, ch = h * s, cx = x - (cw - w) / 2, cy = y - (ch - h) / 2;
  if (focus > 0.01f) gfx_shadow(cx, cy + 10, cw, ch, r, 34, BLACK_A((int)(150 * focus * alpha)));
  gfx_rrect(cx, cy, cw, ch, r, col_alpha(RGB(34, 28, 48), alpha));
  GLuint t = url && *url ? img_get_shaped(url, (int)w, (int)h, r, 1) : 0;
  if (t) gfx_image(t, cx, cy, cw, ch, WHITE_A((int)(255 * alpha)), 0, 0, 1, 1);
  if (focus > 0.01f) {
    gfx_ring_out(cx, cy, cw, ch, r, 4, col_alpha(ACC | 0xff000000u, focus * alpha));
    gfx_glare(cx, cy, cw, ch, r, 0.3f, WHITE_A((int)(40 * focus * alpha)));
  }
}

float ui_button_w(const char *label, const char *icon) {
  return text_width(label, 30, 600, 0) + (icon ? 44 : 0) + 64;
}
void ui_button(const char *label, const char *icon, float x, float y, float h, float focus) {
  float w = ui_button_w(label, icon);
  uint32_t fg = col_mix(WHITE_A(230), WHITE_A(255), focus);
  if (focus < 0.99f) ui_glass(x, y, w, h, h / 2, 1 - focus, (int)(x / 97) % 7);
  lglass_accent(x, y, w, h, h / 2, focus);
  float tx = x + 32;
  if (icon) { icon_draw(icon, tx, y + (h - 32) / 2, 32, fg); tx += 44; }
  text_draw(label, tx, y + (h - 38) / 2, 30, 600, fg, 0, w, ALIGN_LEFT);
}

static struct { char url[256]; float alpha; unsigned frame; } bd; /* the backdrop of this frame */
#define SHADE 0.3f
#define SHADE_LEFT 0.97f
#define SHADE_W (SB_W * 0.8f)
#define SHADE_Y (SB_H * 0.35f)
static float shade_at(float x, float y) { /* how much of the page's colour lies over the picture there */
  float l = SHADE_LEFT * clampf(1 - x / SHADE_W, 0, 1), d = clampf((y - SHADE_Y) / (SB_H - SHADE_Y), 0, 1);
  return 1 - (1 - SHADE) * (1 - l) * (1 - d);
}
#define SOFT_W 96 /* the backdrop as the glass shows it */
#define SOFT_H 54
void ui_glass(float x, float y, float w, float h, float r, float k, int seed) {
  GLuint t = bd.frame == app_frame() && bd.alpha > 0 ? img_get_shaped(bd.url, SOFT_W, SOFT_H, 0, 3) : 0;
  lglass_liquid(t, x, y, w, h, r, x / SB_W, y / SB_H, (x + w) / SB_W, (y + h) / SB_H, bd.alpha, shade_at(x, y + h / 2), shade_at(x + w, y + h / 2), k, seed, h < 70);
}

void ui_backdrop(const char *url, float alpha) {
  if (!url || !*url) return;
  snprintf(bd.url, sizeof bd.url, "%s", url); bd.alpha = alpha; bd.frame = app_frame();
  float asp = 0;
  GLuint t = img_get(url, 1920, 1080, &asp); /* asked for even unseen: its fade starts once it is here */
  if (!t || alpha <= 0) return;
  float u0, v0, u1, v1; img_cover_uv(asp > 0 ? asp : 16.0f / 9, 16.0f / 9, 0, &u0, &v0, &u1, &v1);
  gfx_image(t, 0, 0, SB_W, SB_H, WHITE_A((int)(255 * alpha)), u0, v0, u1, v1);
  gfx_rect(0, 0, SB_W, SB_H, col_alpha(PAGE, SHADE * alpha));
  gfx_rrect_h(0, 0, SHADE_W, SB_H, 0, col_alpha(PAGE, SHADE_LEFT * alpha), col_alpha(PAGE, 0));
  gfx_rrect_v(0, SHADE_Y, SB_W, SB_H - SHADE_Y, 0, col_alpha(PAGE, 0), col_alpha(PAGE, alpha));
}

void ui_backdrop_forget(void) { bd.frame = 0; }

#define NAME_W 1300.0f
#define NAME_MIN 40
void ui_name(const char *name, float x, float y, int px) {
  float w = text_width(name, px, 800, -0.5f);
  int p = w > NAME_W ? (int)(px * NAME_W / w) : px;
  if (p < NAME_MIN) p = NAME_MIN;
  text_draw(name, x, y + (text_line_height(px) - text_line_height(p)) / 2, p, 800, WHITE_A(255), -0.5f, NAME_W, ALIGN_LEFT);
}

void ui_hero(const CvTitle *t, float x, float y, int px, int lines, int imdb) {
  float lw = 0;
  if (t->label[0]) {
    lw = text_width(t->label, 22, 700, 1) + 28;
    gfx_rrect(x, y, lw, 38, 19, ACC | 0xff000000u);
    text_draw(t->label, x + 14, y + 7, 22, 700, WHITE_A(255), 1, lw, ALIGN_LEFT);
    lw += 12;
  }
  if (ui_access_badge(t->access, t->bought, x + lw, y, 38, 1) || lw) y += 56;
  ui_name(t->name, x, y, px); y += px * 1.35f;
  char meta[128]; int n = 0;
  if (t->year) n += snprintf(meta + n, sizeof meta - n, "%d", t->year);
  if (t->type[0]) n += snprintf(meta + n, sizeof meta - n, "%s%s", n ? "  ·  " : "", !strcmp(t->type, "series") ? tr("Series") : !strcmp(t->type, "movie") ? tr("Film") : t->type);
  if (t->minutes) { n += snprintf(meta + n, sizeof meta - n, "%s", n ? "  ·  " : ""); n += cavea_fmt_length(meta + n, sizeof meta - n, t->minutes); }
  if (imdb && t->imdb > 0) n += snprintf(meta + n, sizeof meta - n, "%sIMDb %.1f", n ? "  ·  " : "", t->imdb);
  if (n) text_draw(meta, x, y, 28, 500, WHITE_A(190), 0, 900, ALIGN_LEFT);
  text_draw_wrapped(t->desc, x, y + 50, 900, lines, 26, 400, WHITE_A(170), 0, ALIGN_LEFT, 36);
}

void ui_logo(float x, float y, float h) {
  float w = text_draw("cavea", x, y, (int)h, 800, WHITE_A(255), -0.5f, 400, ALIGN_LEFT);
  float d = h * 0.5f, cx = x + w + 4 + d / 2, cy = y + h * 0.3f;
  gfx_circle(cx, cy, d / 2, ACC | 0xff000000u);
  gfx_rect(cx - d * 0.26f, cy - d * 0.05f, d * 0.52f, d * 0.1f, WHITE_A(255));
  gfx_rect(cx - d * 0.05f, cy - d * 0.26f, d * 0.1f, d * 0.52f, WHITE_A(255));
}

void ui_spinner(float cx, float cy, float r, float alpha) {
  float t = (float)app_now() * 5;
  for (int i = 0; i < 10; i++) {
    float a = t + i * 0.45f, k = (i + 1) / 10.0f;
    gfx_circle(cx + cosf(a) * r, cy + sinf(a) * r, r * 0.14f + r * 0.06f * k, col_alpha(ACC2 | 0xff000000u, k * alpha));
  }
}

void ui_fmt_time(double sec, char *out, int cap) {
  int s = sec > 0 ? (int)sec : 0;
  if (s >= 3600) snprintf(out, cap, "%d:%02d:%02d", s / 3600, s / 60 % 60, s % 60);
  else snprintf(out, cap, "%d:%02d", s / 60, s % 60);
}

float ui_access_badge(const char *access, int bought, float x, float y, float h, float alpha) {
  const char *l; uint32_t c;
  if (!strcmp(access, "AVOD")) { l = tr("Free"); c = RGB(28, 140, 84); }
  else if (bought) { l = tr("Owned"); c = RGB(196, 118, 20); }
  else if (!strcmp(access, "SVOD")) { int in = cavea_subscribed() == 1; l = tr(in ? "Included" : "Subscription"); c = in ? RGB(36, 104, 168) : ACC | 0xff000000u; }
  else if (!strcmp(access, "EST")) { l = tr("Buy"); c = RGB(196, 118, 20); }
  else return 0;
  int px = (int)(h * 0.56f); float w = text_width(l, px, 700, 0) + h * 0.8f;
  gfx_rrect(x, y, w, h, h / 2, col_alpha(c, 0.92f * alpha));
  text_draw(l, x + h * 0.4f, y + (h - text_line_height(px)) / 2, px, 700, WHITE_A((int)(255 * alpha)), 0, w, ALIGN_LEFT);
  return w;
}
void ui_progress(float x, float y, float w, float h, float k) {
  if (k > 1) k = 1;
  float bx = x + 14, bw = w - 28, by = y + h - 18;
  gfx_rrect(bx, by, bw, 6, 3, BLACK_A(140));
  gfx_rrect(bx, by, bw * (k < 0.04f ? 0.04f : k), 6, 3, ACC);
}

#define EDGE_L 100.0f
#define EDGE_R 130.0f
#define EDGE_WAIT 0.25f /* on the way past an edge: nothing */
float ui_edge_scroll(UiEdge *e, int row, float pos, float max, float dt) {
  float px = 0, py, in = 0; int dir = 0;
  if (row >= 0 && app_pointer_on()) {
    app_pointer_at(&px, &py);
    if (px > SB_W - EDGE_R && pos < max - 0.5f) { dir = 1; in = (px - (SB_W - EDGE_R)) / EDGE_R; }
    else if (px < EDGE_L && pos > 0.5f) { dir = -1; in = (EDGE_L - px) / EDGE_L; }
  }
  if (row != e->row || dir != e->dir) { e->row = row; e->dir = dir; e->t = 0; }
  if (dir) e->t += dt;
  e->going = dir && e->t > EDGE_WAIT;
  if (!e->going) return pos;
  app_pointer_busy();
  float ramp = fminf(1, (e->t - EDGE_WAIT) / 0.5f), v = (450 + 750 * fminf(1, in)) * ramp; /* faster towards the screen's edge */
  return dir > 0 ? fminf(max, pos + v * dt) : fmaxf(0, pos - v * dt); /* (the keys may have left it a little past max) */
}

/* ---- the glows ---- */
static GLuint radial(void) {
  static GLuint t;
  if (!t) {
    enum { N = 128 }; static unsigned char px[N * N];
    for (int y = 0; y < N; y++) for (int x = 0; x < N; x++) {
      float dx = (x + 0.5f) / N * 2 - 1, dy = (y + 0.5f) / N * 2 - 1, d = 1 - sqrtf(dx * dx + dy * dy);
      px[y * N + x] = d <= 0 ? 0 : (unsigned char)(255 * d * d * (3 - 2 * d));
    }
    t = gfx_tex_create(px, N, N, 1);
  }
  return t;
}
void ui_glows(float alpha) { ui_glows_col(1.4f * alpha, ACC); }
void ui_glows_col(float alpha, uint32_t col) {
  float t = (float)fmod(app_now(), 3600);
  for (int i = 0; i < 2; i++) {
    float w = 2100, h = 1600, cx = (i ? 1800 : 120) + 200 * sinf(t * 0.33f + i * 2.1f), cy = (i ? 1060 : 20) + 130 * sinf(t * 0.27f + i * 1.3f);
    gfx_alpha_tex_uv(radial(), cx - w / 2, cy - h / 2, w, h, col_alpha(col | 0xff000000u, (i ? 0.26f : 0.32f) * alpha), 0, 0, 1, 1);
  }
}

/* ---- a menu ---- */
#define MENU_ROW 58.0f
#define MENU_VIS 8
#define MENU_PAD 10.0f
static void menu_scroll(UiMenu *m, int n, float dur) {
  int top = (int)(m->top.to + 0.5f);
  if (m->i < top + 1) top = m->i - 1;
  if (m->i > top + MENU_VIS - 2) top = m->i - MENU_VIS + 2;
  if (top > n - MENU_VIS) top = n - MENU_VIS;
  if (top < 0) top = 0;
  if (dur > 0) tween_to(&m->top, (float)top, dur, GLIDE_EASE); else tween_set(&m->top, (float)top);
}
void ui_menu_open(UiMenu *m, int n, int chosen) {
  m->i = chosen;
  tween_set(&m->top, 0); menu_scroll(m, n, 0); tween_set(&m->hl, (float)chosen);
  tween_set(&m->in, 0); tween_to(&m->in, 1, 0.24f, EASE_SNAP);
}
int ui_menu_move(UiMenu *m, int n, int d) {
  if (m->i + d < 0 || m->i + d >= n) return 0;
  m->i += d; menu_scroll(m, n, GLIDE_DUR);
  return 1;
}
void ui_menu_tick(UiMenu *m, float dt) { tween_tick(&m->in, dt); tween_tick(&m->top, dt); tween_tick(&m->hl, dt); }
static void ptr_nothing(int a, int b) { (void)a; (void)b; }
void ui_menu_draw(UiMenu *m, const char *const *labels, int n, int chosen, float x, int right, float y, float minW, float nudgeY, HitFn focus, HitFn close) {
  int vis = n < MENU_VIS ? n : MENU_VIS;
  float w = minW, a = m->in.v;
  for (int i = 0; i < n; i++) { float t = text_width(labels[i], 26, 700, 0) + 24 + 24 + 26 + 26 + 2 * MENU_PAD; if (t > w) w = t; }
  float h = vis * MENU_ROW + 2 * MENU_PAD;
  if (right) x -= w;
  if (x + w > SB_W - 60) x = SB_W - 60 - w;
  if (y + h > SB_H - 40) y = SB_H - 40 - h;
  hit_add_act(0, 0, SB_W, SB_H, ptr_nothing, close, 0, 0);
  hit_add(x, y, w, h, ptr_nothing, 0, 1);
  gfx_opacity_push(a); gfx_offset_push(0, -14 * (1 - a));
  gfx_shadow(x, y + 12, w, h, 26, 40, BLACK_A(150));
  gfx_rrect(x, y, w, h, 26, RGBA(24, 20, 34, 246));
  lglass_shell(x, y, w, h, 26, 0, 0.9f);
  tween_to(&m->hl, (float)m->i, GLIDE_DUR, GLIDE_EASE);
  gfx_clip_push(x, y + MENU_PAD, w, vis * MENU_ROW);
  float ox = x + MENU_PAD, ow = w - 2 * MENU_PAD, y0 = y + MENU_PAD - m->top.v * MENU_ROW, ny = nudgeY * 0.5f;
  lglass_accent(ox, y0 + m->hl.v * MENU_ROW + 2 + ny, ow, MENU_ROW - 4, 18, 1);
  for (int i = 0; i < n; i++) {
    float ry = y0 + i * MENU_ROW;
    if (ry + MENU_ROW < y || ry > y + h) continue;
    int f = i == m->i;
    text_draw(labels[i], ox + 24, ry + (MENU_ROW - text_line_height(26)) / 2 + (f ? ny : 0), 26, f || i == chosen ? 700 : 500, WHITE_A(f || i == chosen ? 255 : 205), 0, 0, ALIGN_LEFT);
    if (i == chosen) icon_draw("check", ox + ow - 24 - 26, ry + (MENU_ROW - 26) / 2 + (f ? ny : 0), 26, f ? WHITE_A(255) : ACC3 | 0xff000000u);
    if (ry >= y && ry + MENU_ROW <= y + h) hit_add(ox, ry, ow, MENU_ROW, focus, i, 0);
  }
  gfx_clip_pop();
  if (n > vis) { /* where it is scrolled to */
    float th = h - 40, kh = th * vis / n;
    gfx_rrect(x + w - 8, y + 20 + (th - kh) * m->top.v / (n - vis), 4, kh, 2, WHITE_A(90));
  }
  gfx_offset_pop(); gfx_opacity_pop();
}
void ui_chevron(float cx, float cy, float k, uint32_t c) {
  float s = 1 - 2 * k;
  for (int i = -10; i <= 10; i++) gfx_circle(cx + i * 0.65f, cy + (3.2f - fabsf((float)i) * 0.64f) * s, 1.45f, c);
}

const char *ui_lang_name(const char *c) {
  static const struct { const char *c, *n; } L[] = { { "ka", "Georgian" }, { "en", "English" }, { "ru", "Russian" }, { "hy", "Armenian" }, { "az", "Azerbaijani" },
    { "tr", "Turkish" }, { "uk", "Ukrainian" }, { "fr", "French" }, { "de", "German" }, { "es", "Spanish" }, { "it", "Italian" } };
  for (size_t i = 0; i < sizeof L / sizeof *L; i++) if (!strncmp(c, L[i].c, 2) && (!c[2] || c[2] == '-')) return tr(L[i].n);
  return !*c || !strcmp(c, "und") ? tr("Unknown language") : c;
}
void ui_clock(time_t t, char *out, int cap) {
  struct tm tm; localtime_r(&t, &tm);
  if (!strcmp(store_get("clockFormat", "24"), "12")) snprintf(out, cap, "%d:%02d %s", tm.tm_hour % 12 ? tm.tm_hour % 12 : 12, tm.tm_min, tm.tm_hour < 12 ? "AM" : "PM");
  else snprintf(out, cap, "%02d:%02d", tm.tm_hour, tm.tm_min);
}
float ui_key_hint(float x, float cy, int key, const char *label, uint32_t col) {
  const float D = 38; float a = ((col >> 24) & 255) / 255.0f, s = key == K_OK ? 22 : 20;
  gfx_circle(x + D / 2, cy, D / 2, WHITE_A((int)(30 * a))); gfx_ring(x, cy - D / 2, D, D, D / 2, 1.5f, WHITE_A((int)(90 * a)));
  icon_draw(key == K_OK ? "k_ok" : key == K_DOWN ? "k_down" : key == K_UP ? "k_up" : key == K_RIGHT ? "k_right" : key == K_LEFT ? "k_left" : "k_back", x + D / 2 - s / 2, cy - s / 2, s, col);
  if (!label) return D;
  return D + 10 + text_draw(label, x + D + 10, cy - text_line_height(22) / 2.0f, 22, 600, col, 0, 0, ALIGN_LEFT);
}
