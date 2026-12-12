/* webOS: the screen saver's request over luna-service2: one subscription, and the answers to it. The power service takes
   the request only from a name its role lets call it, and an answer only from the connection that subscribed. Three
   ways, the first that works:
   - a handle of our own under the app id;
   - where the TV's SDL holds that name already (webOS 26), the system's helper library (libhelpers), which the TV's own
     SDL makes its calls through. Its replies arrive on its own thread;
   - a handle without a name, which a rooted TV lets call anything.
   Our own handle has its own glib context, so nothing here runs on, or waits for, the player's service thread. All of it
   is called from the main thread but for on_helper and on_helper_sent. */
#include "platform/plat.h"
#include <dlfcn.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct LSHandle LSHandle; typedef struct LSMessage LSMessage;
typedef struct { int error_code; char *message; const char *file; int line; const char *func; char pad[64]; } LSErr;
typedef bool (*LSFilterFunc)(LSHandle *sh, LSMessage *reply, void *ctx);
typedef bool (*LSCallFn)(LSHandle *, const char *, const char *, LSFilterFunc, void *, unsigned long *, void *);
static bool (*lsRegister)(const char *, LSHandle **, void *); static bool (*lsAttach)(LSHandle *, void *, void *);
static LSCallFn lsCall, lsCallOne;
static bool (*lsErrInit)(void *); static void (*lsErrFree)(void *); static const char *(*lsPayload)(LSMessage *);
static void *(*gCtxNew)(void); static void *(*gLoopNew)(void *, int); static int (*gCtxIter)(void *, int);
static LSHandle *bus; static void *ctx;
static PlatLunaCb onReply;

static void log_refused(const char *p) {
  const char *v = p ? strstr(p, "\"returnValue\"") : NULL; if (!v) return;
  v += 13; while (*v == ' ' || *v == ':') v++;
  if (strncmp(v, "false", 5)) return;
  const char *t = strstr(p, "\"errorText\""); fprintf(stderr, "[luna] an answer was refused: %.160s\n", t ? t : p);
}

/* ---- the own handle ---- */
#define SYM(lib, var, name) do { *(void **)(&var) = dlsym(lib, name); if (!var) { fprintf(stderr, "[luna] no %s\n", name); return 0; } } while (0)
static int syms(void) { /* the libraries, once */
  static int st; if (st) return st > 0; st = -1;
  void *L = dlopen("libluna-service2.so.3", RTLD_NOW), *G = dlopen("libglib-2.0.so.0", RTLD_NOW);
  if (!L || !G) { fprintf(stderr, "[luna] luna/glib not found\n"); return 0; }
  SYM(L, lsRegister, "LSRegister"); SYM(L, lsAttach, "LSGmainAttach"); SYM(L, lsCall, "LSCall"); SYM(L, lsCallOne, "LSCallOneReply");
  SYM(L, lsPayload, "LSMessageGetPayload"); SYM(L, lsErrInit, "LSErrorInit"); SYM(L, lsErrFree, "LSErrorFree");
  SYM(G, gCtxNew, "g_main_context_new"); SYM(G, gLoopNew, "g_main_loop_new"); SYM(G, gCtxIter, "g_main_context_iteration");
  st = 1; return 1;
}
static int said(int ok, LSErr *e, const char *what) { /* logs what failed */
  if (!ok) fprintf(stderr, "[luna] %s: %d %s\n", what, e->error_code, e->message ? e->message : "?");
  if (e->message) lsErrFree(e);
  return ok;
}
static int open_bus(const char *name) {
  if (!syms()) return 0;
  LSErr e; LSHandle *h = NULL;
  memset(&e, 0, sizeof e); lsErrInit(&e);
  if (!said(lsRegister(name, &h, &e) && h, &e, name ? name : "(no name)")) return 0;
  ctx = gCtxNew(); memset(&e, 0, sizeof e); lsErrInit(&e);
  if (!said(lsAttach(h, gLoopNew(ctx, 0), &e), &e, "attach")) return 0;
  bus = h; return 1;
}
static bool on_bus(LSHandle *h, LSMessage *m, void *u) { (void)h; (void)u; const char *p = lsPayload(m); onReply(p ? p : ""); return true; }
static bool on_bus_sent(LSHandle *h, LSMessage *m, void *u) { (void)h; (void)u; log_refused(lsPayload(m)); return true; }
static int bus_call(LSCallFn f, const char *uri, const char *payload, LSFilterFunc cb) {
  LSErr e; memset(&e, 0, sizeof e); lsErrInit(&e); unsigned long tok = 0;
  return said(f(bus, uri, payload, cb, NULL, &tok, &e), &e, uri);
}

/* ---- the system helper library ---- */
typedef struct { LSFilterFunc cb; void *ud; void *unknown; int multiple; int pub; unsigned long tok; } HCtx; /* libhelpers' HContext */
static int (*hCall)(const char *, const char *, HCtx *); static const char *(*hMsg)(LSMessage *);
static int viaHelper;
typedef struct QMsg { struct QMsg *next; char p[]; } QMsg; /* its replies, waiting for the main thread */
static QMsg *qHead, **qTail = &qHead; static pthread_mutex_t qMu = PTHREAD_MUTEX_INITIALIZER;
static int helpers(void) {
  void *H = dlopen("libhelpers.so.2", RTLD_NOW); if (!H) H = dlopen("libhelpers.so", RTLD_NOW);
  if (H) { *(void **)(&hCall) = dlsym(H, "HLunaServiceCall"); *(void **)(&hMsg) = dlsym(H, "HLunaServiceMessage"); }
  return hCall && hMsg;
}
static bool on_helper(LSHandle *h, LSMessage *m, void *u) {
  (void)h; (void)u; const char *p = hMsg(m); if (!p) p = "";
  QMsg *q = malloc(sizeof *q + strlen(p) + 1); if (!q) return true;
  q->next = NULL; strcpy(q->p, p);
  pthread_mutex_lock(&qMu); *qTail = q; qTail = &q->next; pthread_mutex_unlock(&qMu); return true;
}
static bool on_helper_sent(LSHandle *h, LSMessage *m, void *u) { (void)h; log_refused(hMsg(m)); free(u); return true; }

int plat_luna_subscribe(const char *uri, const char *payload, PlatLunaCb cb) {
  static HCtx sub = { .cb = on_helper, .multiple = 1, .pub = 1 };
  onReply = cb;
  const char *how = "the app's own name";
  if (!open_bus(SB_APP_ID)) {
    viaHelper = helpers() && !hCall(uri, payload, &sub);
    how = viaHelper ? "the system's helper library" : "no name";
    if (!viaHelper && !open_bus(NULL)) return 0;
  }
  fprintf(stderr, "[luna] calls go through %s\n", how);
  return viaHelper || bus_call(lsCall, uri, payload, on_bus);
}
int plat_luna_send(const char *uri, const char *payload) {
  if (!viaHelper) return bus && bus_call(lsCallOne, uri, payload, on_bus_sent);
  HCtx *h = calloc(1, sizeof *h); if (!h) return 0;
  h->cb = on_helper_sent; h->pub = 1;
  if (!hCall(uri, payload, h)) return 1;
  fprintf(stderr, "[luna] %s: not sent\n", uri); free(h); return 0;
}
void plat_luna_pump(void) {
  pthread_mutex_lock(&qMu); QMsg *q = qHead; qHead = NULL; qTail = &qHead; pthread_mutex_unlock(&qMu);
  while (q) { QMsg *n = q->next; onReply(q->p); free(q); q = n; }
  if (bus) for (int n = 0; n < 8 && gCtxIter(ctx, 0); n++) {}
}
