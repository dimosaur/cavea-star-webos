/* What differs per device, behind one small interface. The core never includes a platform
   header: webOS and the Mac preview each implement this file. */
#ifndef SB_PLAT_H
#define SB_PLAT_H
#include <SDL2/SDL.h>

/* before SDL_Init: environment, hints */
void plat_pre_init(const char *appId);
/* where the bundled assets are (fonts, icons) and where to keep data (settings, caches) */
const char *plat_asset_dir(void);
const char *plat_data_dir(void);
/* the window size to ask for; fullscreen on TVs */
void plat_window_size(int *w, int *h, Uint32 *flags);
/* maps an SDL key event to the app's key codes (core/keys.h); 0 = not a key the app uses */
int plat_map_key(const SDL_KeyboardEvent *e);
/* 1 when the platform types text for us (the TV's own on-screen keyboard, the Mac's); 0 = the app draws its own */
int plat_text_input(void);
/* the device's name for logs ("LG webOS 4.4.2 OLED55C9") */
const char *plat_device_name(void);
/* the debug log (Settings): on, app.log in the data folder and the one before it as app.1.log; off, nothing is written
   and both are deleted. plat_log_trim(), called now and then, starts a new one when it has grown long. Nothing off webOS */
void plat_log(int on);
void plat_log_trim(void);
/* the device's RAM in MB (0 when unknown): picks the picture budget and the drawing size */
int plat_mem_total_mb(void);
void plat_thread_background(int nice);  /* the calling thread yields to the drawing thread (and threads it starts inherit it) */
/* an SDL event as the app's life sees it: 1 = back in front (a relaunch, a return from another app),
   -1 = sent to the back, 0 = neither */
int plat_lifecycle(const SDL_Event *e);
/* the TV's screen-saver request: one subscription, its replies reaching cb on the main thread from plat_luna_pump()
   (call it every frame), and the answer to it, which leaves by the connection that subscribed (the power service takes
   it from no other). 0 when it could not be made (always off webOS) */
typedef void (*PlatLunaCb)(const char *payload);
int plat_luna_subscribe(const char *uri, const char *payload, PlatLunaCb cb);
int plat_luna_send(const char *uri, const char *payload);
void plat_luna_pump(void);
/* shows or hides the TV's own pointer (the Magic Remote's): the app puts it away as the TV's own apps do (an arrow
   key, the controls fading over a film); it comes back by itself when the remote moves. Nothing off webOS */
void plat_pointer_visible(int on);
/* the TV's pointer can be hidden by the app (its SDL has the call): else the app's own pointer does not go away
   after a while by itself, only with the TV's (its 485 notice), so a still pointer never stays on screen pointing at nothing */
int plat_pointer_can_hide(void);
#endif
