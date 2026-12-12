/* The Mac preview: a window, keyboard keys standing in for the remote. */
#include "platform/plat.h"
#include "core/keys.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

static char assetDir[1024], dataDir[1024];
void plat_pre_init(const char *appId) { (void)appId;
  const char *a = getenv("CAVEA_ASSETS"); snprintf(assetDir, sizeof assetDir, "%s", a ? a : CAVEA_ASSETS);
  const char *h = getenv("HOME"); snprintf(dataDir, sizeof dataDir, "%s/Library/Application Support/Cavea Star preview", h ? h : "/tmp");
  mkdir(dataDir, 0700);
}
const char *plat_asset_dir(void) { return assetDir; }
const char *plat_data_dir(void) { return dataDir; }
void plat_log(int on) { (void)on; }
void plat_log_trim(void) {}
void plat_window_size(int *w, int *h, Uint32 *flags) {
  *w = 1280; *h = 720; *flags = SDL_WINDOW_OPENGL | SDL_WINDOW_ALLOW_HIGHDPI;
  if (!getenv("CAVEA_SHOW")) *flags |= SDL_WINDOW_HIDDEN; /* (offscreen unless CAVEA_SHOW=1: see main.c) */
}
int plat_map_key(const SDL_KeyboardEvent *e) {
  switch (e->keysym.sym) {
    case SDLK_LEFT: return K_LEFT; case SDLK_RIGHT: return K_RIGHT; case SDLK_UP: return K_UP; case SDLK_DOWN: return K_DOWN;
    case SDLK_RETURN: case SDLK_KP_ENTER: return K_OK;
    case SDLK_ESCAPE: return K_BACK;
    case SDLK_BACKSPACE: return K_DEL;
    case SDLK_SPACE: return K_PLAYPAUSE;
    case SDLK_COMMA: return K_REW; case SDLK_PERIOD: return K_FF;
    default: return K_NONE;
  }
}
const char *plat_device_name(void) { return "Mac preview"; }

int plat_text_input(void) { return getenv("SB_NO_TEXTINPUT") ? 0 : 1; } /* SB_NO_TEXTINPUT=1: preview the app's own keyboard */

void plat_thread_background(int nice) { (void)nice; }
int plat_mem_total_mb(void) { return 0; }
/* the window minimised and brought back stands in for the TV sending the app away and back (focus changes
   on the Mac are only clicks around the desktop) */
int plat_lifecycle(const SDL_Event *e) {
  if (e->type == SDL_APP_DIDENTERFOREGROUND) return 1;
  if (e->type == SDL_APP_DIDENTERBACKGROUND) return -1;
  if (e->type == SDL_WINDOWEVENT) { if (e->window.event == SDL_WINDOWEVENT_RESTORED) return 1; if (e->window.event == SDL_WINDOWEVENT_MINIMIZED) return -1; }
  return 0;
}
int plat_luna_subscribe(const char *uri, const char *payload, PlatLunaCb cb) { (void)uri; (void)payload; (void)cb; return 0; }
int plat_luna_send(const char *uri, const char *payload) { (void)uri; (void)payload; return 0; }
void plat_luna_pump(void) {}
void plat_pointer_visible(int on) { (void)on; }
int plat_pointer_can_hide(void) { return 1; } /* (the window's own pointer: the app's goes away by itself) */
