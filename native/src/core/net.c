#include "core/net.h"
#include "core/ua.h"
#include "platform/plat.h"
#include "cJSON.h"
#include <curl/curl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#ifndef SB_MAC
#include <dlfcn.h>
#endif

/* one cache of TLS sessions and DNS answers for every thread's handle (never the connections: libcurl does not
   support those shared between threads running at once) */
static CURLSH *shareH; static pthread_mutex_t shareMu[8];
static void share_lock(CURL *h, curl_lock_data d, curl_lock_access a, void *u) { (void)h; (void)a; (void)u; pthread_mutex_lock(&shareMu[(unsigned)d & 7]); }
static void share_unlock(CURL *h, curl_lock_data d, void *u) { (void)h; (void)u; pthread_mutex_unlock(&shareMu[(unsigned)d & 7]); }
static void share_start(void) {
  for (int i = 0; i < 8; i++) pthread_mutex_init(&shareMu[i], NULL);
  CURLSH *sh = curl_share_init(); if (!sh) return;
  curl_share_setopt(sh, CURLSHOPT_LOCKFUNC, share_lock); curl_share_setopt(sh, CURLSHOPT_UNLOCKFUNC, share_unlock);
  curl_share_setopt(sh, CURLSHOPT_SHARE, CURL_LOCK_DATA_DNS); curl_share_setopt(sh, CURLSHOPT_SHARE, CURL_LOCK_DATA_SSL_SESSION);
  shareH = sh;
}
static char caPath[1024];

/* ---- requests ------------------------------------------------------------------------------- */
typedef struct Req {
  char *url, *hdr, *post, *method; size_t postLen; NetCb cb; void *ud; long timeoutMs;
  int status; unsigned char *body; size_t len, cap; cJSON *json; /* json: the body already parsed on the worker */
  char *cookies; /* the answer's Set-Cookie values, one per line */
  struct Req *next;
} Req;
static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t cv = PTHREAD_COND_INITIALIZER;
static Req *queue, *queueTail, *finished;
#define WORKERS 5

static size_t on_data(char *p, size_t s, size_t n, void *ud) {
  Req *r = ud; size_t add = s * n;
  if (r->len + add + 1 > r->cap) { size_t cap = (r->len + add + 1) * 2; unsigned char *b = realloc(r->body, cap); if (!b) return 0; r->body = b; r->cap = cap; }
  memcpy(r->body + r->len, p, add); r->len += add; r->body[r->len] = 0; return add;
}
static size_t on_header(char *p, size_t s, size_t n, void *ud) {
  Req *r = ud; size_t len = s * n, k = len;
  if (len > 5 && !strncmp(p, "HTTP/", 5)) { free(r->cookies); r->cookies = NULL; } /* (a redirect's answer before this one) */
  if (len <= 11 || strncasecmp(p, "set-cookie:", 11)) return len;
  p += 11; k -= 11; while (k && *p == ' ') p++, k--; while (k && (p[k - 1] == '\r' || p[k - 1] == '\n')) k--;
  size_t had = r->cookies ? strlen(r->cookies) : 0; char *c = realloc(r->cookies, had + k + 2); if (!c) return len;
  memcpy(c + had, p, k); c[had + k] = '\n'; c[had + k + 1] = 0; r->cookies = c; return len;
}
/* each thread keeps one handle for its requests (the API workers' and the pictures' alike): the connection to a host
   stays open between them (on the TV's CPU a handshake is a tenth of a second) */
static __thread CURL *tlsCurl;
static pthread_key_t tlsKey; static pthread_once_t tlsOnce = PTHREAD_ONCE_INIT;
static void tls_end(void *c) { if (c) curl_easy_cleanup((CURL *)c); }
static void tls_key(void) { pthread_key_create(&tlsKey, tls_end); }
static CURL *thread_handle(const char *url, Req *into, long timeoutMs) {
  if (tlsCurl) curl_easy_reset(tlsCurl);
  else if ((tlsCurl = curl_easy_init())) { pthread_once(&tlsOnce, tls_key); pthread_setspecific(tlsKey, tlsCurl); }
  CURL *c = tlsCurl; if (!c) return NULL;
  curl_easy_setopt(c, CURLOPT_TCP_KEEPALIVE, 1L); curl_easy_setopt(c, CURLOPT_DNS_CACHE_TIMEOUT, 300L); curl_easy_setopt(c, CURLOPT_MAXCONNECTS, 6L);
  if (shareH) curl_easy_setopt(c, CURLOPT_SHARE, shareH);
  curl_easy_setopt(c, CURLOPT_URL, url); curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, on_data); curl_easy_setopt(c, CURLOPT_WRITEDATA, into);
  curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 1L); curl_easy_setopt(c, CURLOPT_MAXREDIRS, 10L); curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
  curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT_MS, 8000L); curl_easy_setopt(c, CURLOPT_TIMEOUT_MS, timeoutMs > 0 ? timeoutMs : 20000L);
  curl_easy_setopt(c, CURLOPT_USERAGENT, CAVEA_UA); curl_easy_setopt(c, CURLOPT_ACCEPT_ENCODING, "");
  if (caPath[0]) curl_easy_setopt(c, CURLOPT_CAINFO, caPath);
  return c;
}
static void perform(Req *r) {
  CURL *c = thread_handle(r->url, r, r->timeoutMs); if (!c) return;
  struct curl_slist *hs = NULL;
  for (char *h = r->hdr, *nl; h && *h; h = nl ? nl + 1 : NULL) { nl = strchr(h, '\n'); if (nl) *nl = 0; if (*h) hs = curl_slist_append(hs, h); if (nl) *nl = '\n'; }
  if (r->post) { curl_easy_setopt(c, CURLOPT_POSTFIELDS, r->post); curl_easy_setopt(c, CURLOPT_POSTFIELDSIZE, (long)r->postLen); }
  if (r->method) curl_easy_setopt(c, CURLOPT_CUSTOMREQUEST, r->method);
  if (hs) curl_easy_setopt(c, CURLOPT_HTTPHEADER, hs);
  curl_easy_setopt(c, CURLOPT_HEADERFUNCTION, on_header); curl_easy_setopt(c, CURLOPT_HEADERDATA, r);
  CURLcode rc = curl_easy_perform(c);
  long code = 0; char *at = NULL; curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &code); curl_easy_getinfo(c, CURLINFO_EFFECTIVE_URL, &at);
  r->status = rc == CURLE_OK ? (int)code : 0;
  if (!at || strcmp(at, r->url)) { free(r->cookies); r->cookies = NULL; } /* (led elsewhere: not the session's) */
  curl_easy_reset(c); /* (nothing of this request stays on the handle) */
  curl_slist_free_all(hs);
}
static void parse_body(Req *r) {
  if (!r->body || r->status < 200 || r->status >= 300 || r->len >= 16u * 1024 * 1024) return;
  const unsigned char *b = r->body; while (*b == ' ' || *b == '\n' || *b == '\r' || *b == '\t') b++;
  if (*b == '{' || *b == '[') r->json = cJSON_ParseWithLength((const char *)r->body, r->len);
}
static void *worker(void *arg) {
  (void)arg; plat_thread_background(5);
  for (;;) {
    pthread_mutex_lock(&mu);
    while (!queue) pthread_cond_wait(&cv, &mu);
    Req *r = queue; queue = r->next; if (!queue) queueTail = NULL;
    pthread_mutex_unlock(&mu);
    perform(r);
    parse_body(r); /* (here, off the drawing thread: tens of ms each on a TV) */
    pthread_mutex_lock(&mu); r->next = finished; finished = r; pthread_mutex_unlock(&mu);
  }
  return NULL;
}
#ifndef SB_MAC
/* OpenSSL 1.0 (the TV's, under its libcurl) is safe across threads only with locks the app hands it: without them
   its shared tables were changed by two requests at once, and a long session ended in a crash inside it (a bad
   pointer in memcmp, called from libcrypto). 1.1 and later lock by themselves (no CRYPTO_num_locks to find): left as
   they are, as is a library someone already gave locks to */
static pthread_mutex_t *sslLocks;
static void ssl_lock(int mode, int n, const char *file, int line) { (void)file; (void)line; if (mode & 1) pthread_mutex_lock(&sslLocks[n]); else pthread_mutex_unlock(&sslLocks[n]); }
static unsigned long ssl_id(void) { return (unsigned long)pthread_self(); }
static void (*sslSetNum)(void *, unsigned long);
static void ssl_threadid(void *id) { sslSetNum(id, (unsigned long)pthread_self()); } /* (each thread its own id: with one id for all, OpenSSL took them for one thread and they blocked each other) */
static void ssl_locks(void) {
  static const char *names[] = { "libcrypto.so.1.0.0", "libcrypto.so.1.0.2", "libcrypto.so.10", "libcrypto.so", NULL };
  void *h = NULL; for (int i = 0; names[i] && !h; i++) h = dlopen(names[i], RTLD_NOW | RTLD_NOLOAD); /* the one curl brought in */
  if (!h) { fprintf(stderr, "[net] tls: no OpenSSL 1.0 loaded (nothing to lock)\n"); return; }
  int (*num)(void) = NULL; void (*setLock)(void (*)(int, int, const char *, int)) = NULL; void *(*getLock)(void) = NULL; void (*setId)(unsigned long (*)(void)) = NULL; int (*setTid)(void (*)(void *)) = NULL;
  *(void **)(&num) = dlsym(h, "CRYPTO_num_locks"); *(void **)(&setLock) = dlsym(h, "CRYPTO_set_locking_callback"); *(void **)(&getLock) = dlsym(h, "CRYPTO_get_locking_callback");
  *(void **)(&setId) = dlsym(h, "CRYPTO_set_id_callback"); *(void **)(&setTid) = dlsym(h, "CRYPTO_THREADID_set_callback");
  if (!num || !setLock) { fprintf(stderr, "[net] tls: OpenSSL locks by itself\n"); return; }
  if (getLock && getLock()) { fprintf(stderr, "[net] tls: OpenSSL already has locks\n"); return; }
  int n = num(); if (n <= 0) return; sslLocks = calloc((size_t)n, sizeof *sslLocks); if (!sslLocks) return;
  for (int i = 0; i < n; i++) pthread_mutex_init(&sslLocks[i], NULL);
  *(void **)(&sslSetNum) = dlsym(h, "CRYPTO_THREADID_set_numeric"); /* from the library itself: it is not in the global names */
  if (setTid && sslSetNum) setTid(ssl_threadid); else if (setId) setId(ssl_id); else { fprintf(stderr, "[net] tls: no thread id call: left as it was\n"); return; }
  setLock(ssl_lock); fprintf(stderr, "[net] tls: OpenSSL 1.0 given %d locks for the request threads\n", n);
}
#endif
void net_init(const char *ca) {
#ifndef SB_MAC
  ssl_locks(); /* before the first request and the worker threads */
#endif
  curl_global_init(CURL_GLOBAL_ALL);
  share_start();
  if (ca) snprintf(caPath, sizeof caPath, "%s", ca);
  for (int i = 0; i < WORKERS; i++) { pthread_t t; if (!pthread_create(&t, NULL, worker, NULL)) pthread_detach(t); }
}
void net_send(const char *method, const char *url, const char *headers, const void *body, size_t len, int timeoutMs, NetCb cb, void *ud) {
  Req *r = calloc(1, sizeof *r); r->url = strdup(url); r->hdr = headers ? strdup(headers) : NULL; r->cb = cb; r->ud = ud; r->timeoutMs = timeoutMs;
  r->method = method && strcmp(method, "POST") ? strdup(method) : NULL;
  if (method) { r->post = malloc(len + 1); if (len) memcpy(r->post, body, len); r->post[len] = 0; r->postLen = len; }
  pthread_mutex_lock(&mu);
  if (queueTail) queueTail->next = r; else queue = r; queueTail = r; pthread_cond_signal(&cv);
  pthread_mutex_unlock(&mu);
}
void net_get_hdr(const char *url, const char *hdr, NetCb cb, void *ud) { net_send(NULL, url, hdr, NULL, 0, 0, cb, ud); }
/* parsed answers are freed on a thread of their own: deleting a catalog's tree (thousands of small blocks, made by a
   worker) took 10-25 ms of a frame on the TV */
typedef struct JF { cJSON *j; struct JF *next; } JF;
static JF *jfHead; static pthread_mutex_t jfMu = PTHREAD_MUTEX_INITIALIZER; static pthread_cond_t jfCv = PTHREAD_COND_INITIALIZER; static int jfThread;
static void *jf_run(void *a) { plat_thread_background(15); (void)a; for (;;) { pthread_mutex_lock(&jfMu); while (!jfHead) pthread_cond_wait(&jfCv, &jfMu); JF *f = jfHead; jfHead = NULL; pthread_mutex_unlock(&jfMu);
    while (f) { JF *n = f->next; cJSON_Delete(f->j); free(f); f = n; } } return NULL; }
void net_json_free(cJSON *j) {
  if (!j) return;
  pthread_mutex_lock(&jfMu);
  if (!jfThread) { pthread_t t; if (pthread_create(&t, NULL, jf_run, NULL) == 0) { pthread_detach(t); jfThread = 1; } }
  if (!jfThread) { pthread_mutex_unlock(&jfMu); cJSON_Delete(j); return; }
  JF *f = malloc(sizeof *f); f->j = j; f->next = jfHead; jfHead = f; pthread_cond_signal(&jfCv); pthread_mutex_unlock(&jfMu);
}
static const unsigned char *curBody; static cJSON *curJson;
cJSON *net_json(const unsigned char *body) {
  if (body && body == curBody && curJson) { cJSON *j = curJson; curJson = NULL; return j; } /* the tree the worker made: the caller owns it */
  return body ? cJSON_Parse((const char *)body) : NULL;
}
static void (*cookieHook)(const char *headers, char *cookies);
void net_on_cookies(void (*f)(const char *headers, char *cookies)) { cookieHook = f; }
void net_pump(void) {
  pthread_mutex_lock(&mu); Req *list = finished; finished = NULL; pthread_mutex_unlock(&mu);
  /* finished is LIFO; deliver in completion order */
  Req *rev = NULL; while (list) { Req *n = list->next; list->next = rev; rev = list; list = n; }
  while (rev) {
    Req *r = rev; rev = r->next;
    if (r->cookies && r->hdr && cookieHook) cookieHook(r->hdr, r->cookies);
    curBody = r->body; curJson = r->json; r->json = NULL;
    if (r->cb) r->cb(r->status, r->body ? r->body : (const unsigned char *)"", r->len, r->ud);
    if (curJson) net_json_free(curJson); /* the callback did not want the tree */
    curJson = NULL; curBody = NULL;
    free(r->url); free(r->hdr); free(r->post); free(r->method); free(r->body); free(r->cookies); free(r);
  }
}
unsigned char *net_fetch_sync(const char *url, size_t *len, int *status, int timeoutMs) {
  Req r; memset(&r, 0, sizeof r); *status = 0; *len = 0;
  CURL *c = thread_handle(url, &r, timeoutMs); if (!c) return NULL;
  CURLcode rc = curl_easy_perform(c); long code = 0; curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &code);
  *status = rc == CURLE_OK ? (int)code : 0; *len = r.len;
  if (*status != 200) { free(r.body); return NULL; }
  return r.body;
}
int net_post_sync(const char *url, const char *const *headers, const void *body, size_t len, int timeoutMs) {
  Req r; memset(&r, 0, sizeof r);
  CURL *c = thread_handle(url, &r, timeoutMs); if (!c) return 0;
  struct curl_slist *hs = NULL; for (int i = 0; headers && headers[i]; i++) hs = curl_slist_append(hs, headers[i]);
  curl_easy_setopt(c, CURLOPT_POSTFIELDS, body); curl_easy_setopt(c, CURLOPT_POSTFIELDSIZE, (long)len);
  if (hs) curl_easy_setopt(c, CURLOPT_HTTPHEADER, hs);
  CURLcode rc = curl_easy_perform(c); long code = 0; curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &code);
  curl_easy_reset(c); curl_slist_free_all(hs); free(r.body);
  return rc == CURLE_OK ? (int)code : 0;
}
