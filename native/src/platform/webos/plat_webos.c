/* LG webOS: the compositor needs the app's identity in the environment before SDL starts, the
   Wayland driver, and the hint that hands the Back key to the app (otherwise the system takes
   it). Remote keys arrive as scancodes defined by the TV's SDL. */
#include "platform/plat.h"
#include "core/keys.h"
#include "cJSON.h"
#include <SDL2/SDL_webOS.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <dlfcn.h>

static char assetDir[1024], dataDir[1024], devName[160];
/* the folder takes a new file (a mount can be read-only, a folder another user's) */
static int writable_dir(const char *d) {
  char p[1100]; snprintf(p, sizeof p, "%s", d);
  for (char *s = p + 1; *s; s++) if (*s == '/') { *s = 0; mkdir(p, 0755); *s = '/'; } mkdir(p, 0755);
  struct stat st; if (stat(d, &st) || !S_ISDIR(st.st_mode)) return 0;
  snprintf(p, sizeof p, "%s/.w%d", d, (int)getpid()); int fd = open(p, O_CREAT | O_WRONLY | O_TRUNC, 0600); if (fd < 0) return 0;
  close(fd); unlink(p); return 1;
}
/* A jailed app's /tmp is its own and goes when it exits: the log moves to the data folder, where it outlives a
   crash and the developer user (group jailer) can read it. The run before is kept as app.1.log. */
#define LOG_MAX (2 * 1024 * 1024)
static int logOn = 1; /* until the settings are read */
static void log_paths(char *p, char *old, size_t cap) { snprintf(p, cap, "%s/app.log", dataDir); snprintf(old, cap, "%s/app.1.log", dataDir); }
static void log_to_data(void) {
  char p[1100], old[1100]; log_paths(p, old, sizeof p);
  rename(p, old);
  int fd = open(p, O_CREAT | O_WRONLY | O_TRUNC, 0640); if (fd < 0) return;
  fchmod(fd, 0640); fflush(stderr); dup2(fd, 2); close(fd); setvbuf(stderr, NULL, _IOLBF, 0);
}
void plat_log(int on) {
  if (on == logOn) return;
  logOn = on;
  if (on) { log_to_data(); fprintf(stderr, "[start] debug log turned on, %s\n", devName); return; }
  int fd = open("/dev/null", O_WRONLY); if (fd < 0) return;
  fflush(stderr); dup2(fd, 2); close(fd);
  char p[1100], old[1100]; log_paths(p, old, sizeof p); unlink(p); unlink(old);
}
void plat_log_trim(void) { struct stat st; if (logOn && !fstat(2, &st) && S_ISREG(st.st_mode) && st.st_size > LOG_MAX) log_to_data(); }
void plat_pre_init(const char *appId) {
  { char lp[256]; snprintf(lp, sizeof lp, "/tmp/%s.log", appId); FILE *f = freopen(lp, "w", stderr); /* the app's log, readable over ssh */
    if (!f) { snprintf(lp, sizeof lp, "/tmp/%s.%d.log", appId, (int)getuid()); f = freopen(lp, "w", stderr); } if (f) fchmod(fileno(f), 0600); /* /tmp is shared by every app: the log is ours alone */ /* /tmp is shared and sticky: a log left by another user (a root run) cannot be taken over */
    if (f) setvbuf(stderr, NULL, _IOLBF, 0); }
  setenv("APPID", appId, 0); setenv("LS2_APPID", appId, 0);
  setenv("SDL_VIDEODRIVER", "wayland", 0);
  if (!getenv("XDG_RUNTIME_DIR")) setenv("XDG_RUNTIME_DIR", "/tmp/xdg", 1);
  SDL_SetHint(SDL_HINT_WEBOS_ACCESS_POLICY_KEYS_BACK, "true");
  SDL_SetHint(SDL_HINT_WEBOS_ACCESS_POLICY_KEYS_EXIT, "true");
  char *base = SDL_GetBasePath(); /* from /proc/self/exe: inside the jail, the jail's own path to the app */
  snprintf(assetDir, sizeof assetDir, "%sassets", base ? base : "./");
  /* the app's writable folder, kept across updates where the install allows it. The first that takes a file:
     - the one a rooted TV has always used (the app runs as root there): its data stays;
     - developer mode (ares-install, jailed as a plain user): LG's jail mounts /media/developer read-write and
       makes it the home, but the folders under apps/ belong to root;
     - the Homebrew Channel's jail mounts /media/internal read-write instead;
     - beside the binary (writable from webOS 4 on, emptied by every update);
     - /tmp, RAM: the settings and the sign-in last until the TV restarts */
  char cands[5][1024]; int nc = 0;
  snprintf(cands[nc++], 1024, "/media/developer/apps/usr/palm/data/%s", appId);
  snprintf(cands[nc++], 1024, "/media/developer/.%s", appId);
  snprintf(cands[nc++], 1024, "/media/internal/.%s", appId);
  if (base) snprintf(cands[nc++], 1024, "%sdata", base);
  snprintf(cands[nc++], 1024, "/tmp/%s", appId);
  if (base) SDL_free(base);
  dataDir[0] = 0; char skipped[600] = ""; size_t sk = 0;
  for (int i = 0; i < nc && !dataDir[0]; i++) {
    if (writable_dir(cands[i])) snprintf(dataDir, sizeof dataDir, "%s", cands[i]);
    else if (sk < sizeof skipped) sk += snprintf(skipped + sk, sizeof skipped - sk, " %s (%s)", cands[i], strerror(errno)); }
  if (!dataDir[0]) snprintf(dataDir, sizeof dataDir, "/tmp/%s", appId);
  chmod(dataDir, 0750); /* (the group: the developer user, for the log) */
  log_to_data();
  fprintf(stderr, "[store] data in %s (uid %d)%s%s\n", dataDir, (int)getuid(), skipped[0] ? "; not usable:" : "", skipped);
  if (!strncmp(dataDir, "/tmp/", 5)) fprintf(stderr, "[store] warning: /tmp is RAM, the settings and the sign-in are lost when the TV restarts\n");
  /* the device, for logs */
  FILE *f = fopen("/var/run/nyx/os_info.json", "r"); char buf[8192] = ""; if (f) { size_t n = fread(buf, 1, sizeof buf - 1, f); buf[n] = 0; fclose(f); }
  const char *r = strstr(buf, "\"webos_release\""); char rel[32] = "?";
  if (r) { r = strchr(r + 15, '"'); if (r) { r++; size_t k = 0; while (*r && *r != '"' && k + 1 < sizeof rel) rel[k++] = *r++; rel[k] = 0; } }
  snprintf(devName, sizeof devName, "LG webOS %s", rel);
}
const char *plat_asset_dir(void) { return assetDir; }
const char *plat_data_dir(void) { return dataDir; }
void plat_window_size(int *w, int *h, Uint32 *flags) { *w = 1920; *h = 1080; *flags = SDL_WINDOW_OPENGL; } /* measured on a 43LK5900 (webOS 4.4): with SDL_WINDOW_FULLSCREEN the compositor hands back a 1280x720 surface; without it, 1920x1080 */
int plat_map_key(const SDL_KeyboardEvent *e) {
  switch (e->keysym.scancode) {
    case SDL_WEBOS_SCANCODE_BACK: return K_BACK;
    case SDL_WEBOS_SCANCODE_CURSOR_SHOW: return K_CURSOR_SHOW; case SDL_WEBOS_SCANCODE_CURSOR_HIDE: return K_CURSOR_HIDE;
    case SDL_WEBOS_SCANCODE_EXIT: return K_EXIT;
    /* media keys come through SDL's Linux table: Play (web 415, KEY_PLAY) and the single play/pause key (10252,
       KEY_PLAYPAUSE) both arrive as AUDIOPLAY and cannot be told apart, so it toggles (Play on a paused film plays,
       as 415 does); Pause (19, KEY_PAUSE) is PAUSE */
    case SDL_SCANCODE_AUDIOPLAY: return K_PLAYPAUSE;
    case SDL_SCANCODE_PAUSE: return K_PAUSE;
    case SDL_SCANCODE_AUDIOREWIND: return K_REW;
    case SDL_SCANCODE_AUDIOFASTFORWARD: return K_FF;
    /* LG's own SDL gives some remote buttons scancodes of its own, past SDL's range, with no keycode (sym 0), so they
       arrived here unknown and did nothing. Measured on a webOS 4.5 set's libSDL2 (PlexNative's key table): the
       separate Play button 450 (evdev KEY_PLAY; Pause beside it is SDL's PAUSE above, which is why Pause worked and
       Play did not on a webOS 6.5 Magic Remote), fast-forward 451 and rewind 452 */
    case 450: return K_PLAY;
    case 451: return K_FF; case 452: return K_REW;
    default: break;
  }
  switch (e->keysym.sym) {
    case SDLK_LEFT: return K_LEFT; case SDLK_RIGHT: return K_RIGHT; case SDLK_UP: return K_UP; case SDLK_DOWN: return K_DOWN;
    case SDLK_RETURN: case SDLK_KP_ENTER: case SDLK_SELECT: return K_OK;
    case SDLK_AC_BACK: case SDLK_ESCAPE: return K_BACK;
    case SDLK_AUDIOPLAY: return K_PLAYPAUSE;
    case SDLK_AUDIOREWIND: return K_REW; case SDLK_AUDIOFASTFORWARD: return K_FF;
    case SDLK_PAUSE: return K_PAUSE;
    case SDLK_BACKSPACE: return K_DEL; /* (the TV's own keyboard) */
    default: break;
  }
  if (e->type == SDL_KEYDOWN && e->keysym.scancode > SDL_SCANCODE_KP_PERIOD) fprintf(stderr, "[key] not used: scancode %d\n", (int)e->keysym.scancode); /* (a remote's key; never what a keyboard types) */
  return K_NONE;
}
const char *plat_device_name(void) { return devName; }

/* the TV's own keyboard: LG's SDL opens it for SDL_StartTextInput (webOS's text_model) where it was built with it, as
   on webOS 26 (SDL 2.0.14; measured: com.webos.app.keyboard shown and hidden with Start / StopTextInput). Known by
   that name in the library, looked for once; without it the app draws its own */
int plat_text_input(void) {
  static int has = -1;
  if (has >= 0) return has;
  has = 0;
  Dl_info di; FILE *f = dladdr((void *)SDL_StartTextInput, &di) && di.dli_fname ? fopen(di.dli_fname, "rb") : NULL;
  static const char want[] = "text_model_activate"; enum { W = sizeof want - 1 };
  char buf[65536 + W]; size_t keep = 0, n;
  while (f && !has && (n = fread(buf + keep, 1, sizeof buf - keep, f)) > 0) {
    n += keep;
    for (size_t i = 0; i + W <= n && !has; i++) if (buf[i] == 't' && !memcmp(buf + i, want, W)) has = 1;
    keep = n < W ? n : W - 1; memmove(buf, buf + n - keep, keep);
  }
  if (f) fclose(f);
  fprintf(stderr, "[kbd] the TV's own keyboard: %s\n", has ? "there" : "not in this TV's SDL (the app's own)");
  return has;
}

#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>
void plat_thread_background(int nice) { setpriority(PRIO_PROCESS, (id_t)syscall(SYS_gettid), nice); } /* per thread on Linux */
int plat_mem_total_mb(void) {
  FILE *f = fopen("/proc/meminfo", "r"); if (!f) return 0;
  char line[128]; long kb = 0; while (fgets(line, sizeof line, f)) if (sscanf(line, "MemTotal: %ld kB", &kb) == 1) break;
  fclose(f); return (int)(kb / 1024);
}
/* the TV sends the app to the back for another app, the home launcher or the screen saver, and a relaunch
   (its icon picked while it runs) brings the same process back: the window loses and regains its focus,
   with the app-level events where SDL gives them. Only a return after a leave counts, so the first focus at
   start is not a resume */
int plat_lifecycle(const SDL_Event *e) {
  static int away;
  int in = 0, out = 0;
  if (e->type == SDL_APP_WILLENTERBACKGROUND || e->type == SDL_APP_DIDENTERBACKGROUND) out = 1;
  else if (e->type == SDL_APP_WILLENTERFOREGROUND || e->type == SDL_APP_DIDENTERFOREGROUND) in = 1;
  else if (e->type == SDL_WINDOWEVENT) switch (e->window.event) {
    case SDL_WINDOWEVENT_FOCUS_LOST: case SDL_WINDOWEVENT_HIDDEN: case SDL_WINDOWEVENT_MINIMIZED: out = 1; break;
    case SDL_WINDOWEVENT_FOCUS_GAINED: case SDL_WINDOWEVENT_SHOWN: case SDL_WINDOWEVENT_RESTORED: in = 1; break;
    default: break; }
  if (out) { if (!away) fprintf(stderr, "[life] to the back (%d/%d)\n", e->type, e->type == SDL_WINDOWEVENT ? e->window.event : 0); away = 1; return -1; }
  if (in && away) { away = 0; fprintf(stderr, "[life] back in front (%d/%d)\n", e->type, e->type == SDL_WINDOWEVENT ? e->window.event : 0); return 1; }
  return 0;
}
/* the TV's own pointer, shown or hidden with the TV's SDL call for it (SDL_webOSCursorVisibility), looked up as the
   app runs: a TV without it keeps its pointer to itself (it sleeps on its own, its 485 notice puts the app's away).
   Never SDL_ShowCursor(SDL_DISABLE): on webOS 4.5 (SDL 2.0.4, 2.0.5) the hidden pointer sent no movement, the only
   thing that showed it again */
static SDL_bool (*cursorVis)(SDL_bool); static int cursorLooked;
int plat_pointer_can_hide(void) {
  if (!cursorLooked) { cursorLooked = 1; void *me = dlopen(NULL, RTLD_NOW); if (me) *(void **)(&cursorVis) = dlsym(me, "SDL_webOSCursorVisibility");
    fprintf(stderr, "[ptr] the TV's pointer call: %s\n", cursorVis ? "there" : "not on this TV (the TV's pointer sleeps on its own)"); }
  return cursorVis != NULL; }
void plat_pointer_visible(int on) { static int last = -1;
  if (!plat_pointer_can_hide()) return; cursorVis(on ? SDL_TRUE : SDL_FALSE);
  if (on != last) { last = on; fprintf(stderr, "[ptr] %s\n", on ? "shown" : "hidden"); } } /* (logged on a change: a hand moving during a film asks it again every second) */
