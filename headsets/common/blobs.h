/* Bright-blob detector of the headset camera readers. */
#ifndef LHSYNC_HEADSETS_COMMON_BLOBS_H
#define LHSYNC_HEADSETS_COMMON_BLOBS_H

#define BL_MAXB 48       /* blobs per frame */
#define BL_SATURATED 250 /* threshold of pass 1, pixel value */

struct bl_bufs {
  unsigned char *scratch; /* the image, w x h */
  unsigned short *cells;  /* per cell: pixels >= T, at least (w / 16) * (h / 16) entries */
  int *lab;               /* per cell: union-find parent, at least (w / 16) * (h / 16) entries */
  unsigned char *hot;     /* per cell: 1 = left out of later passes; hot_cap entries */
  int hot_cap;
};

struct bl_out {
  unsigned long long sx[BL_MAXB]; /* sum of x * 10 + 5 */
  unsigned long long sy[BL_MAXB]; /* sum of y * 10 + 5 */
  unsigned int np[BL_MAXB];       /* pixels >= T */
  int pk[BL_MAXB];                /* brightest pixel in the blob's cells */
};

static int bl_find(int *lab, int x) {
  while (lab[x] != x) {
    lab[x] = lab[lab[x]];
    x = lab[x];
  }
  return x;
}

static int bl_pass(const struct bl_bufs *b, int w, int h, int T, int mark, int nbl, struct bl_out *o) {
  unsigned int n = (unsigned int)(w * h);
  int cw = w >> 4, ch = h >> 4, nc = cw * ch, hot = nc <= b->hot_cap;
  unsigned short *cells = b->cells;
  int *lab = b->lab;
  for (int q = 0; q < nc; q++) cells[q] = 0;
  /* Word test: no byte of the 8 is >= min(T, 128). */
  unsigned long long add = 0x0101010101010101ull * (unsigned long long)(127 - (T - 1 > 127 ? 127 : T - 1));
  const unsigned long long *q8 = (const unsigned long long *)b->scratch;
  unsigned int nw = n >> 3;
  for (unsigned int j = 0; j < nw; j++) {
    unsigned long long x = q8[j];
    if (!(((x + add) | x) & 0x8080808080808080ull)) continue;
    for (int bb = 0; bb < 8; bb++) {
      if ((int)((x >> (8 * bb)) & 0xFF) < T) continue;
      unsigned int px = (j << 3) + (unsigned int)bb;
      int y = (int)(px / (unsigned int)w), xx = (int)(px - (unsigned int)y * (unsigned int)w);
      if ((y >> 4) >= ch || (xx >> 4) >= cw) continue;
      int q = (y >> 4) * cw + (xx >> 4);
      if (hot && b->hot[q]) continue;
      if (cells[q] < 65535) cells[q]++;
    }
  }
  for (int q = 0; q < nc; q++) lab[q] = q;
  for (int cy = 0; cy < ch; cy++)
    for (int cx = 0; cx < cw; cx++) {
      int q = cy * cw + cx;
      if (!cells[q]) continue;
      if (mark && hot)
        for (int dy = -1; dy <= 1; dy++)
          for (int dx = -1; dx <= 1; dx++)
            if (cy + dy >= 0 && cy + dy < ch && cx + dx >= 0 && cx + dx < cw) b->hot[q + dy * cw + dx] = 1;
      int nb[4] = {cx > 0 ? q - 1 : -1, cy > 0 ? q - cw : -1, (cy > 0 && cx > 0) ? q - cw - 1 : -1,
                   (cy > 0 && cx < cw - 1) ? q - cw + 1 : -1};
      for (int e = 0; e < 4; e++)
        if (nb[e] >= 0 && cells[nb[e]]) {
          int r1 = bl_find(lab, q), r2 = bl_find(lab, nb[e]);
          if (r1 != r2) lab[r1] = r2;
        }
    }
  int roots[BL_MAXB], b0 = nbl;
  for (int q = 0; q < nc; q++) {
    if (!cells[q]) continue;
    int r = bl_find(lab, q), bi = -1;
    for (int e = b0; e < nbl; e++)
      if (roots[e] == r) {
        bi = e;
        break;
      }
    if (bi < 0) {
      if (nbl == BL_MAXB) continue;
      bi = nbl++;
      roots[bi] = r;
      o->sx[bi] = o->sy[bi] = 0;
      o->np[bi] = 0;
      o->pk[bi] = 0;
    }
    int x0 = (q % cw) * 16, y0 = (q / cw) * 16;
    for (int y = y0; y < y0 + 16; y++) {
      const unsigned char *row = b->scratch + (unsigned int)y * (unsigned int)w;
      for (int x = x0; x < x0 + 16; x++) {
        int v = row[x];
        if (v > o->pk[bi]) o->pk[bi] = v;
        if (v < T) continue;
        o->sx[bi] += (unsigned long long)(x * 10 + 5);
        o->sy[bi] += (unsigned long long)(y * 10 + 5);
        o->np[bi]++;
      }
    }
  }
  return nbl;
}

/* mean10: the frame mean x 10. thr_min: lowest threshold of pass 2. Returns the number of blobs in o. */
static int bl_scan(const struct bl_bufs *b, int w, int h, int mean10, int thr_min, struct bl_out *o) {
  int nc = (w >> 4) * (h >> 4), T = mean10 * 4 / 10;
  if (T < thr_min) T = thr_min;
  for (int q = 0; q < nc && q < b->hot_cap; q++) b->hot[q] = 0;
  int nbl = bl_pass(b, w, h, BL_SATURATED, 1, 0, o);
  if (T < BL_SATURATED && nc <= b->hot_cap) nbl = bl_pass(b, w, h, T, 0, nbl, o);
  return nbl;
}

#endif
