/* HTTP for the app: requests run on worker threads (libcurl), answers are handed back on the
   main thread from net_pump(), so screens never touch a lock. */
#ifndef SB_NET_H
#define SB_NET_H
#include <stddef.h>

/* status: HTTP status (200..), 0 = network failure. body is NUL-terminated for convenience (len excludes the NUL)
   and is freed after the callback returns. Headers: one "Name: value" per line ("\n" between them), or NULL */
typedef void (*NetCb)(int status, const unsigned char *body, size_t len, void *ud);

void net_init(const char *caBundlePath);  /* caBundlePath may be NULL */
void net_get_hdr(const char *url, const char *headers, NetCb cb, void *ud);
void net_send(const char *method, const char *url, const char *headers, const void *body, size_t len, int timeoutMs, NetCb cb, void *ud);
void net_pump(void);           /* delivers finished requests; call once per frame */
/* an answer that sets cookies: the headers its request went with, and the Set-Cookie values, one per line; on the main
   thread, before that answer's callback */
void net_on_cookies(void (*f)(const char *headers, char *cookies));
/* inside a callback: the JSON body, already parsed on the network worker (else parsed now); the caller owns the tree */
struct cJSON *net_json(const unsigned char *body);
void net_json_free(struct cJSON *j);   /* a parsed answer freed off the drawing thread */
/* a blocking fetch for worker threads of other modules (images); returns malloc'd body or NULL */
unsigned char *net_fetch_sync(const char *url, size_t *len, int *status, int timeoutMs);
/* a blocking POST (headers: a NULL-ended list of "Name: value"): the status, 0 for no answer */
int net_post_sync(const char *url, const char *const *headers, const void *body, size_t len, int timeoutMs);
#endif
