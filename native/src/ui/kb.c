/* SPDX-License-Identifier: GPL-3.0-only */
#include "ui/kb.h"
#include "core/app.h"
#include "core/keys.h"
#include "core/tr.h"
#include "ui/gfx.h"
#include "ui/glass.h"
#include "ui/icon.h"
#include "ui/text.h"
#include "screens/common.h"
#include <math.h>
#include <string.h>

#define COLS 6
#define KW 84.0f
#define KG 8.0f
#define KPITCH 74.0f
#define KH 66.0f
static const char *const EN[] = { "a","b","c","d","e","f","g","h","i","j","k","l","m","n","o","p","q","r","s","t","u","v","w","x","y","z","1","2","3","4","5","6","7","8","9","0" };
static const char *const KA[] = { "ა","ბ","გ","დ","ე","ვ","ზ","თ","ი","კ","ლ","მ","ნ","ო","პ","ჟ","რ","ს","ტ","უ","ფ","ქ","ღ","ყ","შ","ჩ","ც","ძ","წ","ჭ","ხ","ჯ","ჰ" };
enum { A_LANG, A_SPACE, A_DEL, A_CLEAR, A_N }; /* the keys under the letters */

static int letters(const Kb *k) { return k->ka ? (int)(sizeof KA / sizeof *KA) : (int)(sizeof EN / sizeof *EN); }
static const char *letter(const Kb *k, int i, const char *s) {
  static char up[2]; size_t n = strlen(s);
  if (k->ka) return KA[i];
  if (!k->caps || i > 25 || (n && s[n - 1] != ' ')) return EN[i];
  up[0] = (char)(EN[i][0] - 32); return up;
}
static int rows(const Kb *k) { return (letters(k) + COLS - 1) / COLS; } /* (the last row of keys after them) */
static int row_n(const Kb *k, int r) { int left = letters(k) - r * COLS; return r == rows(k) ? A_N : left < COLS ? left : COLS; }
static void key_rect(const Kb *k, int r, int c, float *x, float *y, float *w) {
  *w = r < rows(k) ? KW : (KB_W - (A_N - 1) * KG) / A_N;
  *x = c * (*w + KG); *y = KB_FIELD + 18 + r * KPITCH;
}
static int key_under(const Kb *k, int r, float x) { /* the key of row r nearest above or below x */
  int best = 0; float bd = 1e9f;
  for (int c = 0; c < row_n(k, r); c++) { float kx, ky, w; key_rect(k, r, c, &kx, &ky, &w); float d = fabsf(kx + w / 2 - x); if (d < bd - 0.5f) { bd = d; best = c; } }
  return best;
}

int kb_type(char *s, size_t cap, const char *u) {
  size_t n = strlen(s), a = strlen(u);
  if ((*u == ' ' && (!n || s[n - 1] == ' ')) || n + a >= cap) return 0;
  memcpy(s + n, u, a + 1); return 1;
}
int kb_erase(char *s) {
  size_t n = strlen(s); if (!n) return 0;
  n--; while (n && (s[n] & 0xc0) == 0x80) n--;
  s[n] = 0; return 1;
}
static int press(Kb *k, char *s, size_t cap) {
  if (k->r < rows(k)) return kb_type(s, cap, letter(k, k->r * COLS + k->c, s)) ? KB_TYPED : KB_MOVED;
  switch (k->c) {
  case A_LANG: k->ka = !k->ka; k->r = rows(k); return KB_MOVED;
  case A_SPACE: return kb_type(s, cap, " ") ? KB_TYPED : KB_MOVED;
  case A_DEL: return kb_erase(s) ? KB_TYPED : KB_MOVED;
  default: if (!*s) return KB_MOVED;
    *s = 0; return KB_TYPED;
  }
}
int kb_key(Kb *k, int key, char *s, size_t cap) {
  float x, y, w; key_rect(k, k->r, k->c, &x, &y, &w);
  switch (key) {
  case K_LEFT: if (!k->c) return KB_EDGE; k->c--; return KB_MOVED;
  case K_RIGHT: if (k->c == row_n(k, k->r) - 1) return KB_EDGE; k->c++; return KB_MOVED;
  case K_UP: case K_DOWN: {
    int r = k->r + (key == K_DOWN ? 1 : -1);
    if (r < 0 || r > rows(k)) return KB_EDGE;
    k->r = r; k->c = key_under(k, r, x + w / 2); return KB_MOVED;
  }
  case K_OK: { int r = press(k, s, cap); if (r == KB_TYPED) app_ok_repeats(); return r; }
  default: return KB_EDGE;
  }
}
void kb_tick(Kb *k, float dt) { tween_tick(&k->kx, dt); tween_tick(&k->ky, dt); tween_tick(&k->kw, dt); }

void kb_draw(Kb *k, const char *s, const char *hint, const char *icon, float X, float Y, int on, float nx, float ny, HitFn focus) {
  float x, y, w;
  /* what is typed: its end in view */
  ui_glass(X, Y, KB_W, KB_FIELD, 22, 1, 3);
  if (icon) icon_draw(icon, X + 24, Y + 22, 32, WHITE_A(170));
  float in = icon ? 72 : 28, tx = X + in, tw = KB_W - in - 28, ty = Y + (KB_FIELD - text_line_height(32)) / 2.0f, qw = *s ? text_width(s, 32, 600, 0) : 0, over = qw > tw ? qw - tw : 0;
  gfx_clip_push(tx - 2, Y, tw + 8, KB_FIELD);
  if (*s) text_draw(s, tx - over, ty, 32, 600, WHITE_A(255), 0, 0, ALIGN_LEFT);
  else text_draw(hint, tx + 12, ty, 32, 500, WHITE_A(120), 0, tw - 12, ALIGN_LEFT);
  gfx_rrect(tx + qw - over + 3, Y + 20, 3, 36, 1.5f, col_alpha(ACC2 | 0xff000000u, 0.6f + 0.4f * cosf((float)fmod(app_now(), 1.1) * 5.712f)));
  gfx_clip_pop();
  gfx_offset_push(X, Y);
  for (int r = 0; r <= rows(k); r++) for (int c = 0; c < row_n(k, r); c++) {
    key_rect(k, r, c, &x, &y, &w);
    gfx_rrect(x, y, w, KH, 16, WHITE_A(18)); gfx_ring(x, y, w, KH, 16, 1, WHITE_A(16));
    hit_add(x - KG / 2, y - KG / 2, w + KG, KH + KG, focus, r, c);
  }
  if (k->c >= row_n(k, k->r)) k->c = row_n(k, k->r) - 1;
  key_rect(k, k->r, k->c, &x, &y, &w);
  if (!k->placed) { tween_set(&k->kx, x); tween_set(&k->ky, y); tween_set(&k->kw, w); k->placed = 1; }
  else { tween_to(&k->kx, x, 0.14f, EASE_OUT); tween_to(&k->ky, y, 0.14f, EASE_OUT); tween_to(&k->kw, w, 0.14f, EASE_OUT); }
  if (on) lglass_accent(k->kx.v + nx, k->ky.v + ny, k->kw.v, KH, 16, 1);
  for (int r = 0; r <= rows(k); r++) for (int c = 0; c < row_n(k, r); c++) {
    key_rect(k, r, c, &x, &y, &w);
    int f = on && r == k->r && c == k->c; uint32_t col = WHITE_A(f ? 255 : 220); float cx = x + w / 2 + (f ? nx : 0), cy = y + KH / 2 + (f ? ny : 0);
    if (r < rows(k)) { text_draw(letter(k, r * COLS + c, s), cx, cy - text_line_height(30) / 2.0f, 30, 700, col, 0, 0, ALIGN_CENTER); continue; }
    if (c == A_DEL) { icon_draw("backspace", cx - 15, cy - 15, 30, col); continue; }
    text_draw(c == A_LANG ? (k->ka ? "ABC" : "აბგ") : c == A_SPACE ? tr("Space") : tr("Clear"), cx, cy - text_line_height(22) / 2.0f, 22, 700, col, 0, w - 8, ALIGN_CENTER);
  }
  gfx_offset_pop();
}
