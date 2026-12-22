/* SPDX-License-Identifier: GPL-3.0-only */
/* Sign-in with the cavea.plus account: e-mail, password (shown as dots), Sign in. OK on a field types into it
   (the TV's own keyboard where the TV's SDL has one, else the app's drawn below; a Mac types with its keyboard). The
   password is wiped once sent. */
#include "screens/screens.h"
#include "screens/whos.h"
#include "screens/common.h"
#include "core/app.h"
#include "core/cavea.h"
#include "core/hit.h"
#include "core/keys.h"
#include "core/tr.h"
#include "platform/plat.h"
#include "ui/gfx.h"
#include "ui/osk.h"
#include "ui/text.h"
#include <SDL2/SDL.h>
#include <stdio.h>
#include <string.h>

#define FW 760.0f
#define FH 84.0f

static struct {
  char email[128], pass[128], err[160];
  int zone /* 0 e-mail, 1 password, 2 Sign in */, editing, busy;
  int kbSeen, kbAgain; /* the TV's keyboard: up since typing began; to be opened again if Enter closed it */
  double at;           /* when typing into this field began */
  Osk osk;
  Nudge nudge;
  Tween in;
} L;

static void stop_editing(void) {
  if (!L.editing) return;
  L.editing = 0;
  SDL_StopTextInput();
  osk_close(&L.osk);
}
static void enter(const void *params) {
  memset(L.pass, 0, sizeof L.pass);
  L.err[0] = 0; L.zone = L.email[0] ? 1 : 0; L.editing = L.busy = 0;
  tween_set(&L.in, 0); tween_to(&L.in, 1, 0.4f, EASE_OUT);
}
static void leave(void) { stop_editing(); memset(L.pass, 0, sizeof L.pass); }

static void done(int ok, const char *err, void *ud) {
  L.busy = 0;
  if (ok) {
    char m[256]; snprintf(m, sizeof m, tr("Signed in as %s"), cavea_user_name());
    app_toast(cavea_user_name()[0] ? m : tr("Signed in with your cavea.plus account"));
    if (app_screen() == SCR_LOGIN) { app_back(); whos_known(1); } /* (Back may have left it already) */
  } else snprintf(L.err, sizeof L.err, "%s", tr(err ? err : "Sign-in failed"));
}
static void submit(void) {
  if (L.busy) return;
  if (!strchr(L.email, '@') || !L.pass[0]) { snprintf(L.err, sizeof L.err, tr("Enter your e-mail and password")); return; }
  L.busy = 1; L.err[0] = 0;
  cavea_login(L.email, L.pass, done, NULL);
  memset(L.pass, 0, sizeof L.pass);
}

static void text_rect(void) { /* (where the field is, for the TV's keyboard) */
  SDL_Rect r = { (int)((SB_W - FW) / 2), 400 + L.zone * 150, (int)FW, (int)FH };
  SDL_SetTextInputRect(&r);
}
static void start_editing(void) {
  L.editing = 1; L.err[0] = 0; L.at = app_now(); L.kbSeen = L.kbAgain = 0;
  if (!plat_text_input()) { osk_open(&L.osk); return; }
  text_rect(); SDL_StartTextInput();
}
/* typing goes on in another field, the keyboard staying up */
static void edit_field(int z) {
  L.zone = z;
  if (!L.editing || L.osk.open) { start_editing(); return; }
  L.at = app_now(); L.kbAgain = 1; text_rect();
}
/* Enter / Done: from the e-mail to the password, from the password signs in */
static void next_field(void) {
  if (L.zone == 0) { edit_field(1); return; }
  stop_editing(); L.zone = 2; submit();
}
/* the TV's keyboard closed by itself (Back goes to it, not to the app): the field is left */
static void watch_keyboard(void) {
  if (!L.editing || L.osk.open) return;
  if (SDL_IsScreenKeyboardShown(SDL_GL_GetCurrentWindow())) { L.kbSeen = 1; return; }
  if (!L.kbSeen) return;
  if (L.kbAgain && app_now() - L.at < 1) { L.kbSeen = L.kbAgain = 0; SDL_StopTextInput(); SDL_StartTextInput(); }
  else stop_editing();
}
static void del_char(char *f) { size_t n = strlen(f); while (n && (f[n - 1] & 0xC0) == 0x80) f[--n] = 0; if (n) f[n - 1] = 0; }
static void text(const char *utf8) {
  if (!L.editing || L.zone > 1) return;
  char *f = L.zone ? L.pass : L.email;
  if (*utf8 == '\b' || *utf8 == 127) { del_char(f); return; } /* (a keyboard may send these as text) */
  if (*utf8 == '\r' || *utf8 == '\n') { next_field(); return; }
  if ((unsigned char)*utf8 < 32) return;
  size_t n = strlen(f), add = strlen(utf8);
  if (n + add < sizeof L.email) memcpy(f + n, utf8, add + 1);
}
static int key(int k) {
  if (k == K_BACK && app_key_held() && !(L.editing && L.osk.open && *(L.zone ? L.pass : L.email))) return 1; /* (held, it only erases) */
  if (L.busy) return k != K_BACK;
  if (L.editing) {
    char *f = L.zone ? L.pass : L.email;
    if (L.osk.open) {
      int r = osk_key(&L.osk, k, f, sizeof L.email);
      if (r == 2) { if (k == K_OK) next_field(); else stop_editing(); } /* (Done; Back in an empty field leaves it) */
      else if (!r && (k == K_UP || k == K_BACK)) stop_editing();
      return 1;
    }
    /* a keyboard (the TV's own, or the Mac's): Enter moves on (next_field), Backspace removes a character, Back and Up / Down leave the field */
    if (k == K_OK) { next_field(); return 1; }
    if (k == K_DEL) { del_char(f); return 1; }
    if (k == K_BACK) { stop_editing(); return 1; }
    if (k == K_UP || k == K_DOWN) { stop_editing(); return key(k); }
    return 1;
  }
  switch (k) {
  case K_UP: if (L.zone) L.zone--; else nudge_start(&L.nudge, k); return 1;
  case K_DOWN: if (L.zone < 2) L.zone++; else nudge_start(&L.nudge, k); return 1;
  case K_LEFT: case K_RIGHT: nudge_start(&L.nudge, k); return 1;
  case K_OK:
    if (L.zone == 2) { submit(); return 1; }
    start_editing();
    return 1;
  default: return 0;
  }
}
/* the pointer: pointing at a field or the button focuses it (not while typing), a click types into the field / signs in */
static void ptr_zone(int z, int u) { (void)u; if (!L.editing && !L.busy) L.zone = z; }
static void ptr_go(int z, int u) {
  (void)u; if (L.busy) return;
  if (z < 2) { if (!L.editing || L.zone != z) edit_field(z); return; }
  stop_editing(); L.zone = 2; submit();
}
static void tick(float dt) { tween_tick(&L.in, dt); nudge_tick(&L.nudge, dt); osk_tick(&L.osk, dt); watch_keyboard(); }

static void field(const char *label, const char *value, int secret, float x, float y, int z) {
  int f = L.zone == z, ed = f && L.editing;
  float nx = f ? nudge_x(&L.nudge) : 0;
  text_draw(label, x, y, 26, 600, WHITE_A(180), 0, FW, ALIGN_LEFT);
  y += 40;
  gfx_rrect(x + nx, y, FW, FH, 18, f ? WHITE_A(34) : WHITE_A(16));
  if (f) gfx_ring(x + nx, y, FW, FH, 18, ed ? 3 : 2, ed ? (ACC | 0xff000000u) : WHITE_A(120));
  char dots[128] = "";
  if (secret) { size_t n = strlen(value), o = 0; if (n > 40) n = 40; for (size_t i = 0; i < n; i++, o += 3) memcpy(dots + o, "\xE2\x80\xA2", 3); dots[o] = 0; }
  const char *shown = secret ? dots : value;
  float tw = text_draw(*shown ? shown : (z ? "" : "name@example.com"), x + nx + 28, y + 22, 32, 500, *shown ? WHITE_A(255) : WHITE_A(90), 0, FW - 56, ALIGN_LEFT);
  if (ed && ((int)(app_now() * 2) & 1)) gfx_rect(x + nx + 30 + (*shown ? tw : 0), y + 20, 3, 44, ACC | 0xff000000u);
}

static void draw(void) {
  ui_logo(100, 60, 52);
  float x = (SB_W - FW) / 2, y = 190 - L.osk.a.v * 120 + (1 - L.in.v) * 40;
  gfx_opacity_push(L.in.v);
  text_draw(tr("Sign in to Cavea"), SB_W / 2, y, 56, 800, WHITE_A(255), 0, 1400, ALIGN_CENTER);
  text_draw(tr("Use the e-mail and password of your cavea.plus account"), SB_W / 2, y + 80, 28, 500, WHITE_A(170), 0, 1400, ALIGN_CENTER);
  y += 170;
  field(tr("E-mail"), L.email, 0, x, y, 0);
  field(tr("Password"), L.pass, 1, x, y + 150, 1);
  hit_add_act(x, y + 40, FW, FH, ptr_zone, ptr_go, 0, 0); hit_add_act(x, y + 190, FW, FH, ptr_zone, ptr_go, 1, 0);
  const char *b = L.busy ? tr("Signing in…") : tr("Sign in");
  float bw = ui_button_w(b, NULL);
  hit_add_act(SB_W / 2 - bw / 2, y + 320, bw, 76, ptr_zone, ptr_go, 2, 0);
  ui_button(b, NULL, SB_W / 2 - bw / 2 + (L.zone == 2 ? nudge_x(&L.nudge) : 0), y + 320, 76, L.zone == 2 ? 1 : 0);
  if (L.busy) ui_spinner(SB_W / 2 + bw / 2 + 50, y + 358, 18, 1);
  if (L.err[0]) text_draw(L.err, SB_W / 2, y + 420, 28, 600, RGB(255, 120, 140), 0, 1400, ALIGN_CENTER);
  gfx_opacity_pop();
  if (L.osk.a.v > 0.001f) { float kw = 10 * 76 + 9 * 8; osk_draw(&L.osk, SB_W / 2 - kw / 2, SB_H - osk_height() - 60, kw); }
}

static Screen S = { .enter = enter, .leave = leave, .key = key, .text = text, .tick = tick, .draw = draw, .background = stop_editing };
Screen *login_screen(void) { return &S; }
