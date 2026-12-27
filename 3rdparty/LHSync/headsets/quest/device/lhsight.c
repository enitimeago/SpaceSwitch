// lhsight (Quest): bright-spot reader of the tracking cameras, run as a Frida CModule inside the sensors HAL.
#include "blobs.h"
#include "short_frame.h"

typedef unsigned char u8; typedef unsigned short u16; typedef unsigned int u32; typedef unsigned long long u64;
struct ts { long s; long ns; };
extern int clock_gettime(int, struct ts *);
extern void *memcpy(void *, const void *, unsigned long);
extern int snprintf(char *, unsigned long, const char *, ...);
#define MAXS 128                               // camera buffers
#define MAXC 16                                // camera ids 0..15
#define MAXCELL 2048                           // cells of the hot map; larger images skip the dim pass
#define OUTCAP (1 << 20)                       // bytes of the line ring
#define STATE_BYTES 16384                      // bytes lhsight.js allocates for S
// Polling sleeps until EARLY_US (+ adj) before a camera's predicted next frame.
#define EARLY_US 3000
struct st {
  u8 *slot[MAXS]; int sw[MAXS], sh[MAXS], cam[MAXS], pend[MAXS]; u32 shash[MAXS]; int nslots;
  struct sf_state sf[MAXC];                    // per camera: frame classifier state, found times
  int thr;                                     // lowest threshold of the dim pass
  u8 hot[MAXCELL];
  struct bl_bufs bb;
  char *out; u32 head, tail, ndrop;
  u64 scan_ns; u32 nscan;
  u64 due[MAXC]; u32 npoll;                    // per camera: when to look for the next frame (ns, 0: every poll)
  int adj[MAXC], late[MAXC], slept;            // per camera: extra lead (us), frame found already there on wake-up
};
typedef char st_fits_state_bytes[sizeof(struct st) <= STATE_BYTES ? 1 : -1];
extern struct st S;
static u64 now(void) { struct ts t; clock_gettime(1, &t); return (u64)t.s * 1000000000ull + (u64)t.ns; }
void set_bufs(u8 *scratch, u16 *cells, int *lab, char *out, int thr) {
  S.bb.scratch = scratch; S.bb.cells = cells; S.bb.lab = lab; S.bb.hot = S.hot; S.bb.hot_cap = MAXCELL;
  S.out = out; S.head = S.tail = 0; S.thr = thr;
}
void reset_slots(void) { S.nslots = 0; }
void add_slot(u8 *p, int w, int h, int cam) {
  int i = S.nslots++; S.slot[i] = p; S.sw[i] = w; S.sh[i] = h; S.cam[i] = cam; S.pend[i] = 0;
}
u32 n_drop(void) { return S.ndrop; }
u64 scan_ns(void) { return S.scan_ns; }
u32 n_scan(void) { return S.nscan; }
u32 n_poll(void) { return S.npoll; }
// FNV-1a over 61 bytes spread over the buffer: changes when the camera writes a new frame into it.
static u32 hash(int i) {
  const u8 *p = S.slot[i]; u32 n = (u32)(S.sw[i] * S.sh[i]), step = n / 61, h = 2166136261u;
  for (u32 o = step / 2; o < n; o += step) { h ^= p[o]; h *= 16777619u; }
  return h;
}
void prime(void) { for (int i = 0; i < S.nslots; i++) S.shash[i] = hash(i); }
// Mean x 10 over 4096 samples spread over the image.
static int smean(const u8 *p, u32 n) {
  u32 step = n / 4096, s = 0, c = 0;
  for (u32 o = step / 2; o < n; o += step) { s += p[o]; c++; }
  return (int)(s * 10 / c);
}
static void put(const char *s, int len) {
  u32 used = S.head - S.tail;
  if (used + (u32)len > OUTCAP) { S.ndrop++; return; }
  for (int j = 0; j < len; j++) S.out[(S.head + (u32)j) & (OUTCAP - 1)] = s[j];
  S.head += (u32)len;
}
// Copies up to cap bytes of the ring to dst; returns the count.
int drain(char *dst, int cap) {
  u32 used = S.head - S.tail; int n = (int)(used < (u32)cap ? used : (u32)cap);
  for (int j = 0; j < n; j++) dst[j] = S.out[(S.tail + (u32)j) & (OUTCAP - 1)];
  S.tail += (u32)n;
  return n;
}
// Due time of camera c's next frame after the frame found at t (the last entry of its found times).
static void predict(int c, u64 t) {
  const struct sf_state *f = &S.sf[c];
  u32 n = f->nft - 1, k = n;
  S.due[c] = 0;
  if (n < 24) return;
  u32 best = 1; int be = 0x7fffffff;
  for (u32 sh = 1; sh <= 4; sh++) {
    int e = 0;
    for (u32 i = k - 5; i <= k; i++) {
      int g1 = sf_rel_us(f, i, t) - sf_rel_us(f, i - 1, t), g2 = sf_rel_us(f, i - sh, t) - sf_rel_us(f, i - sh - 1, t);
      e += g1 > g2 ? g1 - g2 : g2 - g1;
    }
    if (e < be) { be = e; best = sh; }
  }
  int v[12];
  for (u32 j = 0; j < 12; j++) {
    int x = sf_rel_us(f, k - j, t) - sf_rel_us(f, k - j - best, t), b = (int)j;
    for (; b > 0 && v[b - 1] > x; b--) v[b] = v[b - 1];
    v[b] = x;
  }
  int C = (v[5] + v[6]) / 2, lo = 0x7fffffff;
  for (u32 j = 1; j <= 3; j++) {
    int p = sf_rel_us(f, k + 1 - best * j, t) + (int)j * C;
    if (p < lo) lo = p;
  }
  if (lo > 0) S.due[c] = t + (u64)lo * 1000ull;
  if (S.late[c]) { S.late[c] = 0; if (S.adj[c] < 8000) S.adj[c] += 1000; }
  else if (S.adj[c] >= 250) S.adj[c] -= 250;
}
static void frame(int i, u64 t) {
  int w = S.sw[i], h = S.sh[i], c = S.cam[i];
  u32 n = (u32)(w * h);
  int mean = smean(S.slot[i], n);
  int is_short = short_frame(&S.sf[c], t, mean);
  predict(c, t);
  u32 k = S.sf[c].k - 1;
  char line[2400]; int L;
  if (!is_short) {
    L = snprintf(line, sizeof line, "F %d %u %llu %d -1\n", c, k, t / 1000, mean);
    put(line, L);
    return;
  }
  u64 t0 = now();
  memcpy(S.bb.scratch, S.slot[i], n);
  struct bl_out o;
  int nbl = bl_scan(&S.bb, w, h, mean, S.thr, &o);
  S.scan_ns += now() - t0; S.nscan++;
  L = snprintf(line, sizeof line, "F %d %u %llu %d %d", c, k, t / 1000, mean, nbl);
  for (int e = 0; e < nbl && L < (int)sizeof line - 40; e++)
    L += snprintf(line + L, sizeof line - L, " %llu %llu %u %d", o.sx[e] / o.np[e], o.sy[e] / o.np[e], o.np[e], o.pk[e]);
  line[L++] = '\n';
  put(line, L);
}
int poll(void) {
  int got = 0, first = S.slept;  // first: this poll follows a sleep until a predicted frame
  S.npoll++;
  S.slept = 0;
  for (int i = 0; i < S.nslots; i++) {
    u32 hh = hash(i);
    if (hh != S.shash[i]) { S.shash[i] = hh; S.pend[i] = 1; if (first) S.late[S.cam[i]] = 1; continue; }
    if (S.pend[i]) { S.pend[i] = 0; frame(i, now()); got++; }
  }
  return got;
}
// Microseconds the next poll can wait: 0 while a frame is pending or a camera has no prediction, else until the first
// due time minus the lead, at most 50 ms.
int idle_us(void) {
  u64 t = now(), due = ~0ull;
  for (int i = 0; i < S.nslots; i++) if (S.pend[i]) return 0;
  for (int c = 0; c < MAXC; c++) {
    if (!S.sf[c].last_t) continue;
    if (!S.due[c]) return 0;
    u64 d = S.due[c] - (u64)(EARLY_US + S.adj[c]) * 1000ull;
    if (d < due) due = d;
  }
  if (due == ~0ull || due <= t) return 0;
  u64 us = (due - t) / 1000;
  if (us > 50000) us = 50000;
  S.slept = us > 1500;
  return (int)us;
}
