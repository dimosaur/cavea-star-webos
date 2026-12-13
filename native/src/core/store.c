#include "platform/plat.h"
#include "core/store.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <fcntl.h>
#include <unistd.h>
#include <dirent.h>
#include <SDL2/SDL.h>

static char dir[1024], path[1100];
/* state.json, with a hash index over its keys: settings are read while drawing (every frame, in places) */
static cJSON *root, **ix; static unsigned ixCap; static int stale = 1, dirty; static Uint32 dirtyAt;

static char *read_all(const char *p, size_t *len) {
  FILE *f = fopen(p, "rb"); if (!f) return NULL;
  fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
  char *b = n >= 0 ? malloc((size_t)n + 1) : NULL; if (!b) { fclose(f); return NULL; } size_t got = fread(b, 1, n, f); fclose(f); b[got] = 0; if (len) *len = got; return b;
}
static int is_cache_path(const char *p);
static int write_all(const char *p, const void *data, size_t len) {
  static unsigned seq; char tmp[1240]; snprintf(tmp, sizeof tmp, "%s.%u.tmp", p, __sync_add_and_fetch(&seq, 1)); /* the writer thread and the exit flush never share one */
  int fd = open(tmp, O_CREAT | O_WRONLY | O_TRUNC, 0600); if (fd < 0) return 0; /* (the state holds the session) */
  size_t w = 0; ssize_t n; while (w < len && (n = write(fd, (const char *)data + w, len - w)) > 0) w += (size_t)n;
  int ok = w == len && (is_cache_path(p) || !fsync(fd)); if (close(fd)) ok = 0;
  if (!ok || rename(tmp, p)) { remove(tmp); return 0; }
  return 1;
}
void store_init(const char *dataDir) {
  snprintf(dir, sizeof dir, "%s", dataDir); snprintf(path, sizeof path, "%s/state.json", dir);
  char *t = read_all(path, NULL); root = t ? cJSON_Parse(t) : NULL; free(t);
  if (!root) root = cJSON_CreateObject();
  chmod(path, 0600);
  char c[1100]; snprintf(c, sizeof c, "%s/cache", dir); mkdir(c, 0755);
}
static unsigned hstr(const char *s) { unsigned h = 2166136261u; while (*s) h = (h ^ (unsigned char)*s++) * 16777619u; return h; }
static cJSON *find(const char *k) {
  if (stale) { stale = 0; unsigned n = (unsigned)cJSON_GetArraySize(root), cap = 64; while (cap < n * 2) cap <<= 1;
    if (cap != ixCap) { free(ix); ix = malloc(cap * sizeof *ix); ixCap = cap; } memset(ix, 0, ixCap * sizeof *ix);
    cJSON *it; cJSON_ArrayForEach(it, root) if (it->string) { unsigned i = hstr(it->string) & (ixCap - 1); while (ix[i] && strcmp(ix[i]->string, it->string)) i = (i + 1) & (ixCap - 1); if (!ix[i]) ix[i] = it; } }
  unsigned i = hstr(k) & (ixCap - 1); cJSON *v;
  while ((v = ix[i]) && strcmp(v->string, k)) i = (i + 1) & (ixCap - 1);
  return v;
}
static unsigned serial = 1;
unsigned store_serial(void) { return serial; }
static void touch(void) { dirty = 1; dirtyAt = SDL_GetTicks(); stale = 1; serial++; }
static struct { char k[32], v[32]; } pv;
void store_preview(const char *k, const char *val) {
  if (!val) k = val = "";
  if (!strcmp(pv.k, k) && !strcmp(pv.v, val)) return;
  snprintf(pv.k, sizeof pv.k, "%s", k); snprintf(pv.v, sizeof pv.v, "%s", val); serial++;
}
const char *store_get(const char *k, const char *def) { return pv.k[0] && !strcmp(k, pv.k) ? pv.v : store_kept(k, def); }
const char *store_kept(const char *k, const char *def) { cJSON *v = find(k); return cJSON_IsString(v) && v->valuestring ? v->valuestring : def; }
void store_set(const char *k, const char *val) {
  const char *cur = store_kept(k, NULL); if (cur && !strcmp(cur, val)) return;
  cJSON_DeleteItemFromObjectCaseSensitive(root, k); cJSON_AddStringToObject(root, k, val); touch(); }
void store_remove(const char *k) { if (find(k)) { cJSON_DeleteItemFromObjectCaseSensitive(root, k); touch(); } }
/* cache files are written on a thread of their own: a disk write in the middle of a frame was a long frame on the TV
   (its flash can take tens of ms) */
#include <pthread.h>
typedef struct CW { char path[1200]; unsigned char *data; size_t len; struct CW *next; } CW;
static CW *cwHead, *cwTail; static pthread_mutex_t cwMu = PTHREAD_MUTEX_INITIALIZER; static pthread_cond_t cwCv = PTHREAD_COND_INITIALIZER; static int cwThread; static int cwBusy; static pthread_cond_t cwDone = PTHREAD_COND_INITIALIZER;
static long capBytes, askBytes;
static void cache_prune_soon(void);
static void *cw_run(void *a) { plat_thread_background(15); (void)a;
  for (;;) { pthread_mutex_lock(&cwMu); cwBusy = 0; pthread_cond_broadcast(&cwDone); while (!cwHead) pthread_cond_wait(&cwCv, &cwMu); CW *w = cwHead; cwHead = w->next; if (!cwHead) cwTail = NULL; cwBusy = 1; pthread_mutex_unlock(&cwMu);
    int ok = write_all(w->path, w->data, w->len), cache = is_cache_path(w->path); size_t n = w->len; free(w->data); free(w); if (!ok && !cache) fprintf(stderr, "[store] could not write the state file\n");
    if (cache) { static long written; written += (long)n; if (!ok) { fprintf(stderr, "[cache] a write failed (the disk full?): pruning now\n"); cache_prune_soon(); written = 0; } else if (written > capBytes / 8 && capBytes > 0) { cache_prune_soon(); written = 0; } } } /* (kept under its cap while running, not only at start) */
  return NULL; }
static void write_later(const char *path, unsigned char *own, size_t len) { /* own: malloc'd, taken */
  CW *w = malloc(sizeof *w); snprintf(w->path, sizeof w->path, "%s", path); w->data = own; w->len = len; w->next = NULL;
  pthread_mutex_lock(&cwMu);
  if (!cwThread) { pthread_t t; if (pthread_create(&t, NULL, cw_run, NULL) == 0) { pthread_detach(t); cwThread = 1; } }
  if (!cwThread) { pthread_mutex_unlock(&cwMu); write_all(w->path, w->data, w->len); free(w->data); free(w); return; }
  if (cwTail) cwTail->next = w; else cwHead = w; cwTail = w; pthread_cond_signal(&cwCv); pthread_mutex_unlock(&cwMu);
}
static void writes_wait(void) { pthread_mutex_lock(&cwMu); while (cwThread && (cwHead || cwBusy)) pthread_cond_wait(&cwDone, &cwMu); pthread_mutex_unlock(&cwMu); }
static void cache_path(const char *key, char *out, size_t cap);
void cache_write(const char *key, const unsigned char *data, size_t len) { char p[1200]; cache_path(key, p, sizeof p); unsigned char *c = malloc(len ? len : 1); memcpy(c, data, len); write_later(p, c, len); }
void store_flush(void) { writes_wait(); /* (an older state still queued never lands after this one) */ if (!dirty) return;
  dirty = 0; char *x = cJSON_PrintUnformatted(root); if (!x) return; if (!write_all(path, x, strlen(x))) fprintf(stderr, "[store] could not write the state file\n"); free(x); }
void store_pump(void) { if (!dirty || SDL_GetTicks() - dirtyAt <= 1500) return; dirty = 0; char *x = cJSON_PrintUnformatted(root); if (x) write_later(path, (unsigned char *)x, strlen(x)); }

/* ---- file cache ---------------------------------------------------------------------------- */
static void cache_path(const char *key, char *out, size_t cap) {
  unsigned long long h1 = 1469598103934665603ULL; unsigned h2 = 2166136261u; for (const unsigned char *p = (const unsigned char *)key; *p; p++) { h1 = (h1 ^ *p) * 1099511628211ULL; h2 = (h2 ^ *p) * 16777619u; }
  snprintf(out, cap, "%s/cache/%016llx%08x", dir, h1, h2);
}
unsigned char *cache_read(const char *key, long maxAge, size_t *len) {
  char p[1200]; cache_path(key, p, sizeof p);
  struct stat st; if (stat(p, &st)) return NULL;
  if (maxAge > 0 && time(NULL) - st.st_mtime > maxAge) return NULL;
  unsigned char *b = (unsigned char *)read_all(p, len);
  if (b) { struct timespec ts[2] = { { 0, UTIME_NOW }, { 0, UTIME_OMIT } }; utimensat(AT_FDCWD, p, ts, 0); } /* last used: the access time (the change time says how fresh it is) */
  return b;
}
/* pictures on screen (and the ones just drawn): never pruned. The picture cache hands the names over now and then */
static pthread_mutex_t protMu = PTHREAD_MUTEX_INITIALIZER; static char (*prot)[40]; static int nprot;
void cache_basename(const char *key, char *out, size_t cap) { char p[1200]; cache_path(key, p, sizeof p); const char *b = strrchr(p, '/'); snprintf(out, cap, "%s", b ? b + 1 : p); }
void cache_protect_set(const char (*names)[40], int n) { pthread_mutex_lock(&protMu); free(prot); prot = n > 0 ? malloc(sizeof *prot * (size_t)n) : NULL; nprot = prot ? n : 0; if (prot) memcpy(prot, names, sizeof *prot * (size_t)n); pthread_mutex_unlock(&protMu); }
static int is_protected(const char *name) { int r = 0; pthread_mutex_lock(&protMu); for (int i = 0; i < nprot && !r; i++) r = !strcmp(prot[i], name); pthread_mutex_unlock(&protMu); return r; }
/* the cache folder is kept under a cap, the least recently used files going first (the TV's app partition has
   little room: a full one breaks installs). Run once at start, on a thread of its own */
typedef struct { char name[40]; time_t at; long size; } CEnt;
static int cent_cmp(const void *a, const void *b) { time_t x = ((const CEnt *)a)->at, y = ((const CEnt *)b)->at; return x < y ? -1 : x > y; }
static void *prune_run(void *a) { (void)a; plat_thread_background(15);
  char d[1100]; snprintf(d, sizeof d, "%s/cache", dir); DIR *dd = opendir(d); if (!dd) return NULL;
  int n = 0, cap = 4096; CEnt *e = malloc(cap * sizeof *e); long total = 0; struct dirent *de;
  while ((de = readdir(dd))) { if (de->d_name[0] == '.' || strlen(de->d_name) >= sizeof e[0].name) continue; char p[1200]; snprintf(p, sizeof p, "%s/%s", d, de->d_name); struct stat st; if (stat(p, &st) || !S_ISREG(st.st_mode)) continue;
    if (n == cap) { cap *= 2; e = realloc(e, cap * sizeof *e); } snprintf(e[n].name, sizeof e[n].name, "%s", de->d_name); e[n].at = st.st_atime > st.st_mtime ? st.st_atime : st.st_mtime; e[n].size = st.st_size; total += st.st_size; n++; }
  closedir(dd);
  { /* the cap: 15% of what the cache could take (the space free and its own), 32 MB at
       least (a nearly full TV still keeps Home's pictures), never more than asked; the disk never left under 16 MB */
    struct statvfs v; long long fr = -1; if (!statvfs(d, &v)) fr = (long long)v.f_bavail * (long long)v.f_frsize;
    if (fr >= 0) { long long c = (fr + total) * 15 / 100; if (c < 32LL << 20) c = 32LL << 20; if (askBytes > 0 && c > askBytes) c = askBytes; if (fr < 16LL << 20) { long long sh = total - ((16LL << 20) - fr); c = sh < (8LL << 20) ? (8LL << 20) : sh < c ? sh : c; } capBytes = (long)c; } }
  if (total > capBytes) { qsort(e, n, sizeof *e, cent_cmp); long goal = capBytes * 3 / 4; int del = 0, kept = 0;
    for (int i = 0; i < n && total > goal; i++) { if (is_protected(e[i].name)) { kept++; continue; } /* (on screen: kept) */ char p[1200]; snprintf(p, sizeof p, "%s/%s", d, e[i].name); if (!remove(p)) { total -= e[i].size; del++; } }
    if (kept) fprintf(stderr, "[cache] %d pictures on screen kept\n", kept);
    fprintf(stderr, "[cache] %d files removed, %ld KB kept\n", del, total / 1024); }
  free(e); return NULL;
}
void cache_prune_start(int capMb) { askBytes = capBytes = (long)capMb * 1024 * 1024; /* (the real cap: worked out at each prune, prune_run) */
  pthread_t t; if (!pthread_create(&t, NULL, prune_run, NULL)) pthread_detach(t); }
static int is_cache_path(const char *p) { return strstr(p, "/cache/") != NULL; }
static void cache_prune_soon(void) { static Uint32 lastAt; Uint32 now = SDL_GetTicks(); if (lastAt && now - lastAt < 20000) return; lastAt = now; pthread_t t; if (capBytes > 0 && !pthread_create(&t, NULL, prune_run, NULL)) pthread_detach(t); }
int cache_file(const char *key, long maxAge, char *p, size_t cap) {
  cache_path(key, p, cap); struct stat st; if (stat(p, &st)) return 0;
  return !(maxAge > 0 && time(NULL) - st.st_mtime > maxAge);
}

