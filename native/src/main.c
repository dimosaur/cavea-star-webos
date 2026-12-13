/* SPDX-License-Identifier: GPL-3.0-only */
/* Cavea Star: start-up, the frame loop, and development switches for the Mac preview:
   CAVEA_SHOW=1 shows the window (otherwise it draws offscreen), CAVEA_SCRIPT="<frame>:<key>,..." presses keys (and
   moves, clicks or turns the wheel: "<frame>:move x y", "click x y", "wheel n"),
   CAVEA_SHOT=<png> CAVEA_SHOT_FRAME=<n> saves that frame and quits. */
#include "core/app.h"
#include "core/cavea.h"
#include "core/keys.h"
#include "core/net.h"
#include "core/store.h"
#include "platform/plat.h"
#include "screens/screens.h"
#include "ui/gfx.h"
#include "ui/gl.h"
#include "ui/icon.h"
#include "ui/img.h"
#include "ui/text.h"
#include "video/video.h"
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"
#include <SDL2/SDL.h>
#include <locale.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef SB_MAC
static void screenshot(const char *path, int w, int h) {
  unsigned char *px = malloc((size_t)w * h * 4), *flip = malloc((size_t)w * h * 4);
  glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, px);
  for (int y = 0; y < h; y++) memcpy(flip + (size_t)y * w * 4, px + (size_t)(h - 1 - y) * w * 4, (size_t)w * 4);
  stbi_write_png(path, w, h, 4, flip, w * 4);
  free(px); free(flip);
  fprintf(stderr, "[dev] screenshot %s\n", path);
}

static int script_key(const char *n) {
  static const struct { const char *n; int k; } K[] = { { "left", K_LEFT }, { "right", K_RIGHT }, { "up", K_UP }, { "down", K_DOWN },
    { "ok", K_OK }, { "back", K_BACK }, { "play", K_PLAYPAUSE } };
  for (size_t i = 0; i < sizeof K / sizeof *K; i++) if (!strcmp(n, K[i].n)) return K[i].k;
  return 0;
}
static void script_step(unsigned frame) {
  static const char *script = (const char *)1;
  if (script == (const char *)1) script = getenv("CAVEA_SCRIPT");
  if (!script) return;
  char buf[2048]; snprintf(buf, sizeof buf, "%s", script);
  for (char *tok = strtok(buf, ","); tok; tok = strtok(NULL, ",")) {
    char *c = strchr(tok, ':'); if (!c) continue;
    *c = 0;
    if ((unsigned)atoi(tok) != frame) continue;
    if (!strncmp(c + 1, "text=", 5)) { app_text(c + 6); continue; }
    float px, py; /* "300:move 400 600", "320:click 400 600", "340:wheel -1" (layout units) */
    if (sscanf(c + 1, "move %f %f", &px, &py) == 2) { app_pointer_move(px, py); continue; }
    if (sscanf(c + 1, "click %f %f", &px, &py) == 2) { app_pointer_button(1, px, py); app_pointer_button(0, px, py); continue; }
    if (sscanf(c + 1, "wheel %f", &py) == 1) { app_pointer_wheel(0, py); continue; }
    if (!strcmp(c + 1, "hold") || !strcmp(c + 1, "release")) { app_key(K_OK, c[1] == 'h', 0); continue; } /* OK held down, let go */
    int k = script_key(c + 1);
    if (k) { app_key(k, 1, 0); app_key(k, 0, 0); }
  }
}
#endif

int main(int argc, char **argv) {
  (void)argc; (void)argv;
  setlocale(LC_NUMERIC, "C");
  plat_pre_init(SB_APP_ID);
#ifdef SB_MAC
  if (!getenv("CAVEA_SHOW")) SDL_SetHint(SDL_HINT_MAC_BACKGROUND_APP, "1");
#endif
  if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_TIMER) != 0) { fprintf(stderr, "SDL_Init: %s\n", SDL_GetError()); return 1; }
#ifdef SB_MAC
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_COMPATIBILITY);
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 2); SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 1);
#else
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 2);
#endif
  SDL_GL_SetAttribute(SDL_GL_RED_SIZE, 8); SDL_GL_SetAttribute(SDL_GL_GREEN_SIZE, 8);
  SDL_GL_SetAttribute(SDL_GL_BLUE_SIZE, 8); SDL_GL_SetAttribute(SDL_GL_ALPHA_SIZE, 8);
  SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 0); SDL_GL_SetAttribute(SDL_GL_STENCIL_SIZE, 0);
  store_init(plat_data_dir());
  plat_log(!strcmp(store_get("debugLog", "false"), "true"));
  accent_apply();
  cache_prune_start(40);

  int w, h; Uint32 flags; plat_window_size(&w, &h, &flags);
#ifdef SB_MAC
  if (!getenv("CAVEA_SHOW")) flags |= SDL_WINDOW_HIDDEN;
#endif
  SDL_Window *win = SDL_CreateWindow("Cavea Star", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, w, h, flags);
  SDL_GLContext ctx = win ? SDL_GL_CreateContext(win) : NULL;
  if (!win || !ctx) { fprintf(stderr, "[start] window: %s\n", SDL_GetError()); return 1; }
  SDL_GL_SetSwapInterval(1);
  SDL_StopTextInput();
  int dw, dh; SDL_GL_GetDrawableSize(win, &dw, &dh);
  fprintf(stderr, "[start] %s window %dx%d drawable %dx%d\n", plat_device_name(), w, h, dw, dh);
  if (!gfx_init(dw, dh)) return 1;
#ifdef SB_MAC
  if (SDL_GetWindowFlags(win) & SDL_WINDOW_HIDDEN) { /* no screen: frames go into a picture of the window's size */
    dw = 1920; dh = 1080; gfx_resize(dw, dh);
    static GfxTarget screen;
    if (gfx_target_create(&screen, dw, dh)) gfx_set_screen_fbo(screen.fbo);
  }
#endif
  char p[1100]; snprintf(p, sizeof p, "%s/cacert.pem", plat_asset_dir()); net_init(p);
  img_init(); img_set_draw_scale(gfx_scale());
  if (plat_mem_total_mb() >= 1200) img_set_budget_mb(96);
  if (!text_init(plat_asset_dir(), gfx_scale())) return 1;
  icon_init(plat_asset_dir());
  video_init(SB_APP_ID);
  video_set_surface(dw, dh);
  app_init();
  screens_init();

#ifdef SB_MAC
  const char *shot = getenv("CAVEA_SHOT");
  unsigned shotAt = shot ? (unsigned)atoi(getenv("CAVEA_SHOT_FRAME") ? getenv("CAVEA_SHOT_FRAME") : "60") : 0;
#endif
  Uint64 last = SDL_GetPerformanceCounter();
  while (!app_quitting()) {
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
      if (e.type == SDL_QUIT) app_quit();
      else if (e.type == SDL_KEYDOWN || e.type == SDL_KEYUP) {
        int k = plat_map_key(&e.key);
        if (k) app_key(k, e.type == SDL_KEYDOWN, e.key.repeat);
      } else if (e.type == SDL_TEXTINPUT) app_text(e.text.text);
      else if (e.type == SDL_MOUSEMOTION) { if (e.motion.x || e.motion.y) app_pointer_move(e.motion.x * SB_W / w, e.motion.y * SB_H / h); } /* (a 0,0 is no place: some TVs send one) */
      else if (e.type == SDL_MOUSEBUTTONDOWN || e.type == SDL_MOUSEBUTTONUP) { if (e.button.button == SDL_BUTTON_LEFT) app_pointer_button(e.type == SDL_MOUSEBUTTONDOWN, e.button.x * SB_W / w, e.button.y * SB_H / h); }
      else if (e.type == SDL_MOUSEWHEEL) app_pointer_wheel((float)e.wheel.x, (float)e.wheel.y);
      else if (e.type == SDL_WINDOWEVENT && e.window.event == SDL_WINDOWEVENT_SIZE_CHANGED) {
        SDL_GL_GetDrawableSize(win, &dw, &dh); gfx_resize(dw, dh); video_set_surface(dw, dh); SDL_GetWindowSize(win, &w, &h);
      }
      if (e.type == SDL_WINDOWEVENT && e.window.event == SDL_WINDOWEVENT_LEAVE) app_pointer_leave();
      if (plat_lifecycle(&e) < 0) app_background();
    }
    Uint64 now = SDL_GetPerformanceCounter();
    float dt = (float)((now - last) / (double)SDL_GetPerformanceFrequency());
    last = now;
    if (dt > 0.1f) dt = 0.1f;
#ifdef SB_MAC
    script_step(app_frame());
#endif
    net_pump(); cavea_pump(); img_pump(); img_frame(); store_pump(); plat_luna_pump(); video_pump();
    if (app_frame() % 600 == 0) plat_log_trim();
    app_tick(dt);
    text_frame_begin();
    gfx_begin(video_live() ? RGBA(0, 0, 0, 0) : PAGE); /* the video plane shows through alpha 0 */
    app_draw();
    gfx_end();
    img_release_unused(video_live() ? 12 : 0); /* (a film plays: the pictures of the pages under it go) */
#ifdef SB_MAC
    if (shot && app_frame() == shotAt) { screenshot(shot, dw, dh); app_quit(); }
#endif
    SDL_GL_SwapWindow(win);
#ifdef SB_MAC
    if (SDL_GetWindowFlags(win) & SDL_WINDOW_HIDDEN) SDL_Delay(16);
#endif
  }
  app_close();
  video_unload();
  store_flush();
  SDL_GL_DeleteContext(ctx);
  SDL_DestroyWindow(win);
  SDL_Quit();
  return 0;
}
