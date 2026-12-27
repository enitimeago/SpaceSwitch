/* Short-exposure frame classifier of the Quest camera reader, one state per camera. */
#ifndef LHSYNC_HEADSETS_COMMON_SHORT_FRAME_H
#define LHSYNC_HEADSETS_COMMON_SHORT_FRAME_H

#define SF_HIST 32                   /* found times kept per camera */
#define SF_PAUSE_NS 200000000ull     /* 200 ms without a frame: the found-time history starts over */
#define SF_NCYC 10                   /* cycles the cycle test sums its gaps over */
#define SF_PH_LOCK 10                /* net votes from which the held place counts */
#define SF_PH_MAX 60                 /* net votes held at most */
#define SF_PH_MISS 5                 /* votes taken off per vote for another place */
#define SF_PH_GAP_NS 75000000ull     /* 75 ms between frames: the held place is dropped */
#define SF_EM_TAU 8                  /* frames of a running mean */
#define SF_EM_WARM 10                /* frames before the odd-place test runs */

struct sf_state {
  unsigned long long ft[SF_HIST]; /* found times, ns; frame i at ft[i % SF_HIST] */
  unsigned int nft;               /* found times since the last start-over */
  unsigned long long last_t;      /* found time of the last frame, ns; 0 before the first */
  unsigned int k;                 /* frames classified */
  int m1, m2;                     /* the previous two means x 10 */
  int nostrict, nalt;             /* frames since the last strict short frame; of these, frames passing alt */
  int cyes, cno;                  /* strict frames the cycle test named short, and long */
  int ph, phn;                    /* held place (k % 3) and its net votes */
  int em[3], nem;                 /* running mean x 10 per place, and frames in them */
};

/* Found time of frame i relative to t, us. */
static int sf_rel_us(const struct sf_state *s, unsigned int i, unsigned long long t) {
  return (int)((long long)(s->ft[i % SF_HIST] - t) / 1000);
}

/* Cycle test over the gaps of the last SF_NCYC cycles: 1 short, 0 long, -1 no 3-frame cycle in the gaps (yet). */
static int sf_cycle_short(const struct sf_state *s) {
  unsigned int n = s->nft; /* this frame is n - 1 */
  if (n < 3 * SF_NCYC + 2) return -1;
  int g[3] = {0, 0, 0}; /* summed gaps before: this frame, the frame before, the frame before that */
  for (unsigned int j = 0; j < 3 * SF_NCYC; j++) g[j % 3] += sf_rel_us(s, n - 1 - j, s->ft[(n - 2 - j) % SF_HIST]);
  int lo = 0;
  for (int j = 1; j < 3; j++)
    if (g[j] > g[lo]) lo = j;
  int a = g[(lo + 1) % 3], b = g[(lo + 2) % 3];
  if (g[lo] * 10 < (a + b) * 7 || g[lo] * 10 > (a + b) * 14 || (a < b ? a * 10 < b * 6 : b * 10 < a * 6)) return -1;
  return lo == 1; /* the long gap lies before the previous frame */
}

static int short_frame(struct sf_state *s, unsigned long long t, int mean) {
  if (s->last_t && t - s->last_t > SF_PH_GAP_NS) s->phn = 0;
  if (s->nft && t - s->ft[(s->nft - 1) % SF_HIST] >= SF_PAUSE_NS) s->nft = 0;
  s->ft[s->nft % SF_HIST] = t;
  s->nft++;
  s->last_t = t;

  unsigned int k = s->k++;
  int a = s->m1, b = s->m2;
  s->m2 = a;
  s->m1 = mean;
  int lo = a < b ? a : b;
  int strict = k >= 2 && mean * 10 < lo * 6, alt = k >= 1 && mean * 10 < a * 6;
  if (strict) s->nostrict = s->nalt = 0;
  else if (s->nostrict < 100000) {
    s->nostrict++;
    s->nalt += alt;
  }
  int cyc = sf_cycle_short(s);
  if (strict && cyc >= 0 && s->cyes + s->cno < 1000000) {
    if (cyc) s->cyes++;
    else s->cno++;
  }
  if (s->cno * 4 > s->cyes + 4) cyc = -1;

  /* Odd place: a place whose running mean is more than 15 % off the average of the other two, while those two differ by
   * less than a quarter of that difference. */
  int p = (int)(k % 3);
  int *e = s->em;
  if (s->nem < 3) e[p] = mean;
  else e[p] += (mean - e[p]) / SF_EM_TAU;
  if (s->nem < 1000000) s->nem++;
  int oddp = -1;
  for (int j = 0; j < 3 && s->nem >= SF_EM_WARM; j++) {
    int q = e[(j + 1) % 3], r = e[(j + 2) % 3], sum = q + r, d = 2 * e[j] - sum, qr = q - r;
    if (d < 0) d = -d;
    if (qr < 0) qr = -qr;
    if (20 * d > 3 * sum && 4 * qr < d) oddp = j;
  }
  if (oddp >= 0) cyc = -1;

  /* Votes for the held place: strict frames, cycle-test short frames, frames at the odd place. */
  if (strict || cyc == 1 || oddp == p) {
    if (s->phn > 0 && s->ph != p) s->phn -= SF_PH_MISS;
    else {
      s->ph = p;
      if (s->phn < SF_PH_MAX) s->phn++;
    }
    if (s->phn <= 0) {
      s->ph = p;
      s->phn = 1;
    }
  }
  int place = oddp >= 0 ? p == oddp : s->phn >= SF_PH_LOCK ? p == s->ph : -1;
  return strict || (place >= 0 ? place
                    : cyc >= 0 ? cyc
                               : alt && s->nostrict >= 60 && s->nalt * 4 >= s->nostrict);
}

#endif
