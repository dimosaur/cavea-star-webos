/* SPDX-License-Identifier: GPL-3.0-only */
#include "ui/svgpic.h"
#include "ui/icon.h"
#include "stb_image.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_NODES 400
#define MAX_ATTRS 14
#define MAX_DEPTH 24
typedef struct { char *k, *v; } Attr;
typedef struct Node { char *tag; Attr a[MAX_ATTRS]; int na; struct Node *child, *last, *next; } Node;
typedef struct { float a, b, c, d, e, f; } Mat; /* x' = a x + c y + e, y' = b x + d y + f */
typedef struct { Node *n; int count; float *px; /* premultiplied */ int W; } Doc;

static const char *attr(const Node *n, const char *k) { for (int i = 0; i < n->na; i++) if (!strcmp(n->a[i].k, k)) return n->a[i].v; return NULL; }
static float num(const Node *n, const char *k, float def) { const char *v = attr(n, k); return v ? strtof(v, NULL) : def; }

/* ---- the file as a tree (in a copy that it cuts up) ---- */
static Node *parse(Doc *D, char *s) {
  Node *stack[MAX_DEPTH]; int dep = 0; Node *root = NULL;
  while ((s = strchr(s, '<'))) {
    s++;
    if (*s == '?' || *s == '!') continue;
    if (*s == '/') { if (dep) dep--; continue; }
    if (D->count == MAX_NODES) return NULL;
    Node *n = &D->n[D->count++]; n->tag = s;
    while (*s && *s != ' ' && *s != '>' && *s != '/' && *s != '\n') s++;
    int shut = 0;
    while (*s && *s != '>') {
      if (*s == '/') { *s++ = 0; shut = 1; continue; }
      if (*s == ' ' || *s == '\n' || *s == '\t' || *s == '\r') { *s++ = 0; continue; }
      char *k = s; while (*s && *s != '=' && *s != '>') s++;
      if (*s != '=') break;
      *s++ = 0; char q = *s; if (q != '"' && q != '\'') return NULL;
      char *v = ++s; s = strchr(s, q); if (!s) return NULL;
      *s++ = 0; if (n->na < MAX_ATTRS) n->a[n->na++] = (Attr){ k, v };
    }
    if (!*s) return NULL;
    *s++ = 0;
    if (dep) { Node *p = stack[dep - 1]; if (p->last) p->last->next = n; else p->child = n; p->last = n; } else if (!root) root = n;
    if (!shut) { if (dep == MAX_DEPTH) return NULL; stack[dep++] = n; }
  }
  return root;
}
static Node *by_id(Doc *D, const char *ref) { /* "url(#a)" */
  const char *h = ref ? strchr(ref, '#') : NULL; if (!h) return NULL;
  size_t l = strcspn(++h, ")");
  for (int i = 0; i < D->count; i++) { const char *id = attr(&D->n[i], "id"); if (id && strlen(id) == l && !strncmp(id, h, l)) return &D->n[i]; }
  return NULL;
}

static Mat mul(Mat m, Mat n) { /* n first, then m */
  return (Mat){ m.a * n.a + m.c * n.b, m.b * n.a + m.d * n.b, m.a * n.c + m.c * n.d, m.b * n.c + m.d * n.d, m.a * n.e + m.c * n.f + m.e, m.b * n.e + m.d * n.f + m.f };
}
static Mat inverse(Mat m) {
  float k = m.a * m.d - m.b * m.c; k = fabsf(k) > 1e-9f ? 1 / k : 0;
  return (Mat){ m.d * k, -m.b * k, -m.c * k, m.a * k, (m.c * m.f - m.d * m.e) * k, (m.b * m.e - m.a * m.f) * k };
}
static Mat transform(const char *t) {
  Mat m = { 1, 0, 0, 1, 0, 0 };
  while (t && *t) {
    const char *p = strchr(t, '('); if (!p) break;
    float v[6] = { 0 }; int n = 0; const char *q = p + 1;
    while (n < 6 && *q && *q != ')') { char *e; v[n] = strtof(q, &e); if (e == q) { q++; continue; } n++; q = e; while (*q == ' ' || *q == ',') q++; }
    while (*t == ' ' || *t == ',') t++;
    if (!strncmp(t, "translate", 9)) m = mul(m, (Mat){ 1, 0, 0, 1, v[0], n > 1 ? v[1] : 0 });
    else if (!strncmp(t, "scale", 5)) m = mul(m, (Mat){ v[0], 0, 0, n > 1 ? v[1] : v[0], 0, 0 });
    else if (!strncmp(t, "matrix", 6)) m = mul(m, (Mat){ v[0], v[1], v[2], v[3], v[4], v[5] });
    else if (!strncmp(t, "rotate", 6)) {
      float r = v[0] * 3.14159265f / 180, c = cosf(r), s = sinf(r);
      m = mul(m, (Mat){ c, s, -s, c, v[1] - c * v[1] + s * v[2], v[2] - s * v[1] - c * v[2] });
    }
    if (!(t = strchr(p, ')'))) break;
    t++;
  }
  return m;
}
static void color(const char *s, float *c) { /* r g b a, 0..1 */
  unsigned v = 0; c[0] = c[1] = c[2] = 0; c[3] = 1;
  if (*s == '#') {
    v = (unsigned)strtoul(s + 1, NULL, 16);
    if (strlen(s) == 4) v = (v >> 8 & 15) * 0x110000 | (v >> 4 & 15) * 0x1100 | (v & 15) * 0x11;
    for (int i = 0; i < 3; i++) c[i] = (v >> (16 - 8 * i) & 255) / 255.0f;
  } else if (!strncmp(s, "rgb", 3)) { if (sscanf(strchr(s, '(') ? strchr(s, '(') + 1 : "", "%f,%f,%f,%f", c, c + 1, c + 2, c + 3) >= 3) for (int i = 0; i < 3; i++) c[i] /= 255; }
  else if (!strcmp(s, "none") || !strcmp(s, "transparent")) c[3] = 0;
}

/* ---- pictures inside it ---- */
static unsigned char *picture(const Node *n, int *w, int *h) {
  const char *v = attr(n, "xlink:href"); if (!v) v = attr(n, "href");
  const char *s = v ? strstr(v, "base64,") : NULL; if (!s) return NULL;
  s += 7; size_t len = strlen(s), o = 0; unsigned char *b = malloc(len); unsigned acc = 0; int bits = 0, ch; if (!b) return NULL;
  for (; *s && *s != '='; s++) {
    int d = *s >= 'A' && *s <= 'Z' ? *s - 'A' : *s >= 'a' && *s <= 'z' ? *s - 'a' + 26 : *s >= '0' && *s <= '9' ? *s - '0' + 52 : *s == '+' ? 62 : *s == '/' ? 63 : -1;
    if (d < 0) continue;
    acc = acc << 6 | (unsigned)d; bits += 6;
    if (bits >= 8) { bits -= 8; b[o++] = (unsigned char)(acc >> bits); }
  }
  unsigned char *px = stbi_load_from_memory(b, (int)o, w, h, &ch, 4); free(b);
  return px;
}
static void sample(const unsigned char *p, int w, int h, float u, float v, float *c) { /* (u, v in its pixels; between four of them, see-through ones weighing nothing) */
  u -= 0.5f; v -= 0.5f; int x = (int)floorf(u), y = (int)floorf(v); float fx = u - x, fy = v - y, a = 0, r[3] = { 0 };
  for (int j = 0; j < 2; j++) for (int i = 0; i < 2; i++) {
    int X = x + i < 0 ? 0 : x + i >= w ? w - 1 : x + i, Y = y + j < 0 ? 0 : y + j >= h ? h - 1 : y + j;
    const unsigned char *q = p + ((size_t)Y * w + X) * 4; float k = (i ? fx : 1 - fx) * (j ? fy : 1 - fy) * q[3] / 255.0f;
    a += k; for (int n = 0; n < 3; n++) r[n] += k * q[n] / 255.0f;
  }
  for (int n = 0; n < 3; n++) c[n] = a > 0 ? r[n] / a : 0;
  c[3] = a;
}

/* ---- painting ---- */
typedef struct { const Node *grad, *stop[32]; float at[32], col[32][4]; int n; float x1, y1, dx, dy, l2; /* a gradient */
  unsigned char *pic; int pw, ph; Mat inv; /* a pattern's picture */ float flat[4]; float box[4]; } Paint;
static void paint_at(const Paint *P, float x, float y, float *c) {
  if (P->pic) {
    float u = P->inv.a * x + P->inv.c * y + P->inv.e, v = P->inv.b * x + P->inv.d * y + P->inv.f;
    u = (u - P->box[0]) / P->box[2]; v = (v - P->box[1]) / P->box[3]; u -= floorf(u); v -= floorf(v);
    sample(P->pic, P->pw, P->ph, u * P->pw, v * P->ph, c); return;
  }
  if (!P->grad) { memcpy(c, P->flat, sizeof P->flat); return; }
  float u = (x - P->box[0]) / P->box[2], v = (y - P->box[1]) / P->box[3], t = P->l2 > 0 ? ((u - P->x1) * P->dx + (v - P->y1) * P->dy) / P->l2 : 1; int i = 0;
  while (i < P->n && P->at[i] <= t) i++;
  if (i == 0 || i == P->n) { memcpy(c, P->col[i ? P->n - 1 : 0], 4 * sizeof *c); return; }
  float w = P->at[i] - P->at[i - 1], k = w > 0 ? (t - P->at[i - 1]) / w : 1;
  for (int j = 0; j < 4; j++) c[j] = P->col[i - 1][j] + (P->col[i][j] - P->col[i - 1][j]) * k;
}
static float blend(int mode, float b, float s) { /* 1 overlay, 2 hard light */
  if (mode == 1) { float t = b; b = s; s = t; }
  return mode ? (s <= 0.5f ? 2 * b * s : 1 - 2 * (1 - b) * (1 - s)) : s;
}
static void put(float *d, const float *c, float k, int mode) {
  float a = c[3] * k; if (a <= 0) return;
  float ab = d[3];
  for (int j = 0; j < 3; j++) { float cb = ab > 0 ? d[j] / ab : 0, s = mode ? (1 - ab) * c[j] + ab * blend(mode, cb, c[j]) : c[j]; d[j] = d[j] * (1 - a) + s * a; }
  d[3] = ab + a * (1 - ab);
}
static void draw(Doc *D, const Node *n, Mat m, const unsigned char *clip, float op, int mode) {
  if (!strcmp(n->tag, "defs") || !strcmp(n->tag, "clipPath")) return;
  const int W = D->W; unsigned char *own = NULL;
  m = mul(m, transform(attr(n, "transform"))); op *= num(n, "opacity", 1);
  const char *st = attr(n, "style"); if (st) mode = strstr(st, "mix-blend-mode:overlay") ? 1 : strstr(st, "mix-blend-mode:hard-light") ? 2 : mode;
  const Node *cp = by_id(D, attr(n, "clip-path"));
  if (cp) { /* its shapes, in this element's own place, and within the clips so far */
    own = calloc((size_t)W * W, 1); if (!own) return;
    for (const Node *c = cp->child; c; c = c->next) {
      const char *d = attr(c, "d"); if (!d) continue;
      Mat cm = mul(m, transform(attr(c, "transform"))); unsigned char *k = icon_path_mask(d, &cm.a, W, NULL);
      for (int i = 0; k && i < W * W; i++) if (k[i] > own[i]) own[i] = k[i];
      free(k);
    }
    for (int i = 0; clip && i < W * W; i++) own[i] = (unsigned char)(own[i] * clip[i] / 255);
    clip = own;
  }
  const char *d = attr(n, "d"), *fill = attr(n, "fill");
  if (!strcmp(n->tag, "path") && d && (!fill || strcmp(fill, "none"))) {
    Paint *P = calloc(1, sizeof *P); unsigned char *k = P ? icon_path_mask(d, &m.a, W, P->box) : NULL;
    const Node *f = fill && !strncmp(fill, "url", 3) ? by_id(D, fill) : NULL;
    if (P) {
      if (f && !strcmp(f->tag, "linearGradient")) {
        P->grad = f; P->x1 = num(f, "x1", 0); P->y1 = num(f, "y1", 0); P->dx = num(f, "x2", 1) - P->x1; P->dy = num(f, "y2", 0) - P->y1; P->l2 = P->dx * P->dx + P->dy * P->dy;
        for (const Node *s = f->child; s && P->n < 32; s = s->next) { const char *c = attr(s, "stop-color"); P->at[P->n] = num(s, "offset", 0); color(c ? c : "#000", P->col[P->n]); P->col[P->n][3] *= num(s, "stop-opacity", 1); P->n++; }
        if (!P->n) P->grad = NULL; /* (nothing painted: flat stays see-through) */
      } else if (f && !strcmp(f->tag, "pattern")) { P->inv = inverse(transform(attr(f, "patternTransform"))); if (f->child) P->pic = picture(f->child, &P->pw, &P->ph); }
      else if (!f) color(fill ? fill : "#000", P->flat);
    }
    Mat inv = inverse(m);
    for (int y = 0; k && y < W; y++) for (int x = 0; x < W; x++) {
      int i = y * W + x; float a = k[i] / 255.0f * (clip ? clip[i] / 255.0f : 1) * op; if (a <= 0) continue;
      float X = x + 0.5f, Y = y + 0.5f, c[4]; paint_at(P, inv.a * X + inv.c * Y + inv.e, inv.b * X + inv.d * Y + inv.f, c); put(D->px + i * 4, c, a, mode);
    }
    if (P) free(P->pic);
    free(k); free(P);
  } else if (!strcmp(n->tag, "image")) {
    int w, h; unsigned char *p = picture(n, &w, &h); float iw = num(n, "width", 0), ih = num(n, "height", 0); Mat inv = inverse(m);
    if (p && iw > 0 && ih > 0) {
      const char *ar = attr(n, "preserveAspectRatio"); float sx = iw / w, sy = ih / h, ox = 0, oy = 0;
      if (!ar || strcmp(ar, "none")) { float s = fminf(sx, sy); sx = sy = s; ox = (iw - w * s) / 2; oy = (ih - h * s) / 2; }
      for (int y = 0; y < W; y++) for (int x = 0; x < W; x++) {
        int i = y * W + x; float a = (clip ? clip[i] / 255.0f : 1) * op; if (a <= 0) continue;
        float X = x + 0.5f, Y = y + 0.5f, u = (inv.a * X + inv.c * Y + inv.e - ox) / sx, v = (inv.b * X + inv.d * Y + inv.f - oy) / sy, c[4];
        if (u < 0 || v < 0 || u >= w || v >= h) continue;
        sample(p, w, h, u, v, c); put(D->px + i * 4, c, a, mode);
      }
    }
    free(p);
  }
  for (const Node *c = n->child; c && strcmp(n->tag, "path"); c = c->next) draw(D, c, m, clip, op, mode);
  free(own);
}

int svgpic_is(const unsigned char *data, size_t len) { return len > 5 && (!memcmp(data, "<svg", 4) || !memcmp(data, "<?xml", 5)); }
unsigned char *svgpic_render(const unsigned char *data, size_t len, int px) {
  if (px < 1 || px > 1024 || len > 2 << 20) return NULL;
  Doc D = { .n = calloc(MAX_NODES, sizeof(Node)), .px = calloc((size_t)px * px * 4, sizeof(float)), .W = px };
  char *s = malloc(len + 1); unsigned char *out = NULL;
  if (D.n && D.px && s) {
    memcpy(s, data, len); s[len] = 0;
    Node *root = parse(&D, s);
    if (root && !strcmp(root->tag, "svg")) {
      float w = num(root, "width", 0), h = num(root, "height", 0), x = 0, y = 0; const char *vb = attr(root, "viewBox");
      if (vb) sscanf(vb, "%f %f %f %f", &x, &y, &w, &h);
      if (w > 0 && h > 0 && (out = malloc((size_t)px * px * 4))) {
        for (const Node *c = root->child; c; c = c->next) draw(&D, c, (Mat){ px / w, 0, 0, px / h, -x * px / w, -y * px / h }, NULL, 1, 0);
        for (int i = 0; i < px * px; i++) { float a = D.px[i * 4 + 3]; for (int j = 0; j < 4; j++) { float v = j == 3 ? a : a > 0 ? D.px[i * 4 + j] / a : 0; out[i * 4 + j] = (unsigned char)(fminf(fmaxf(v, 0), 1) * 255 + 0.5f); } }
      }
    }
  }
  free(s); free(D.n); free(D.px);
  return out;
}
