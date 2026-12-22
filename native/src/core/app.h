/* SPDX-License-Identifier: GPL-3.0-only */
/* The app: a stack of screens, the frame clock, and the small helpers the UI toolkit asks for. */
#ifndef CAVEA_APP_H
#define CAVEA_APP_H
#include <stddef.h>
#include "core/anim.h"

typedef enum { SCR_LOGIN = 0, SCR_HOME, SCR_FILMS, SCR_SERIES, SCR_WATCHLIST, SCR_TITLE, SCR_PLAYER, SCR_SEARCH, SCR_SETTINGS, SCR_WHO, SCR_STUDIO, SCR_N } Scr;
typedef struct {
  void (*enter)(const void *params); /* params: the screen's own struct, copied by the screen if kept */
  void (*leave)(void);
  int (*key)(int k);                 /* 1 = handled; Back unhandled pops the stack */
  void (*text)(const char *utf8);    /* typed text (the TV's own keyboard, the Mac's) */
  void (*tick)(float dt);
  void (*draw)(void);
  void (*background)(void);          /* the app was sent to the back (Home, another input) */
} Screen;

void app_init(void);
void app_register(Scr s, Screen *sc);
void app_go(Scr s, const void *params); /* pushes */
void app_replace(Scr s, const void *params); /* the stack becomes this screen alone */
void app_tab(Scr s); /* a page of the top bar: the first screen alone, or s over it */
void app_back(void);
Scr app_screen(void);
int app_quitting(void);
void app_quit(void);
void app_close(void); /* the app ends: the screen on top leaves */
void app_background(void);

void app_key(int k, int down, int repeat);
/* the Magic Remote pointer (and the Mac's mouse), in layout units */
void app_pointer_move(float x, float y);
void app_pointer_button(int down, float x, float y);
void app_pointer_wheel(float dx, float dy);
void app_pointer_busy(void);              /* a page moving because of it: kept out, what it points at focused once that stops */
void app_pointer_leave(void);             /* onto something over the app (the TV's own keyboard), or off the window */
int app_pointer_on(void);                 /* out on the page (pointing), not put away */
void app_pointer_at(float *x, float *y);
void app_text(const char *utf8);
void app_tick(float dt);
void app_draw(void);

double app_now(void); /* seconds, monotonic */
unsigned app_frame(void);
float app_idle(void); /* seconds since the last key */
int app_key_held(void);
void app_ok_repeats(void); /* the OK being handled types or erases: held, it goes on */

/* the edge: a push that way and back, over the element's own place */
typedef struct { Timer1 t; float dx, dy; } Nudge;
void nudge_start(Nudge *n, int k);
void nudge_tick(Nudge *n, float dt);
float nudge_x(const Nudge *n);
float nudge_y(const Nudge *n);

/* the colours: Cavea's magenta accent (ACC, lighter ACC2/ACC3, text on it ACC_FG), the page */
#include <stdint.h>
extern uint32_t ACC, ACC2, ACC3, ACC_FG;
uint32_t acc_a(float a); /* the accent with an alpha */
/* the accents Settings offers (the first is Cavea's own), and the one chosen taken on */
typedef struct { const char *key, *name; unsigned rgb; } Accent;
extern const Accent ACCENTS[];
extern const int NACCENTS;
void accent_apply(void);
#define PAGE RGB(14, 10, 24)

/* a short message at the bottom of the screen */
void app_toast(const char *msg);
void app_toast_for(const char *msg, float secs); /* a longer one to read */
#endif
