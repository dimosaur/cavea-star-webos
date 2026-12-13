/* Persistent state: settings and the sign-in, kept as one JSON document in the data folder and written back a
   moment after a change (never on every key), and a file cache for the pictures. */
#ifndef SB_STORE_H
#define SB_STORE_H
#include "cJSON.h"

void store_init(const char *dataDir);
const char *store_get(const char *key, const char *def);
const char *store_kept(const char *key, const char *def); /* past a preview */
void        store_preview(const char *key, const char *value); /* shown in place of the kept one until the next, never written; NULL: none */
void        store_set(const char *key, const char *value);
void        store_remove(const char *key);
unsigned    store_serial(void);    /* bumps on every change: a value read once stays good while it holds */
void        store_flush(void);     /* writes now if dirty */
void        store_pump(void);      /* writes a little after the last change; call per frame */

/* file caches: bytes under a name (hashed from the key), with an age in seconds */
unsigned char *cache_read(const char *key, long maxAgeSec, size_t *len);
int            cache_file(const char *key, long maxAgeSec, char *path, size_t cap);  /* 1: a copy exists (and is young enough); its path */
void           cache_prune_start(int capMb);  /* the cache folder kept under capMb, least recently used first (a thread) */
void           cache_write(const char *key, const unsigned char *data, size_t len);
void           cache_basename(const char *key, char *out, size_t cap);   /* the file a key is kept in (its name only) */
void           cache_protect_set(const char (*names)[40], int n);     /* these files are never pruned (the pictures on screen) */
#endif
