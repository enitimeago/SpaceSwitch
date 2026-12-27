// Acquisition: hypotheses from ray pairs, their support, thinning, bright rays, lamps.
#include "core/solve/solver.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <unordered_map>

#include "core/math/linalg.h"
#include "core/solve/body.h"
#include "core/solve/constants.h"
#include "core/solve/identity.h"
#include "core/solve/rays.h"

namespace lhsync {

// Hypotheses from ray pairs: one ray per station, both through their stations (2-ray minimal solver).
void Solver::Hypotheses(const Rays &r, const std::vector<V3> &S, std::vector<X4> &H, int M) {
  H.clear();
  size_t N = r.size(), K = S.size();
  if (N < 2 || K < 2) return;
  // Each ray pair is tried on every ordered pair of stations. With more than four stations fewer ray pairs are drawn,
  // so the number of hypotheses stays near that of four.
  if (K > 4) M = std::max(400, (int)(M * 12 / (K * (K - 1))));
  std::uniform_int_distribution<size_t> U(0, N - 1);
  const double c10 = std::cos(10 / kDeg);
  std::vector<std::pair<size_t, size_t>> pr;
  for (int t = 0; t < M; t++) {
    size_t i = U(rng_), j = U(rng_);
    if (dot(r.D[i], r.D[j]) < c10) pr.push_back({i, j});
  }
  for (size_t ka = 0; ka < K; ka++)
    for (size_t kb = 0; kb < K; kb++) {
      if (ka == kb) continue;
      V3 Dv = S[ka] - S[kb];  // R Dv = (oi + l di) - (oj + m dj)
      for (auto &ij : pr) {
        V3 oi = r.O[ij.first], di = r.D[ij.first], oj = r.O[ij.second], dj = r.D[ij.second];
        V3 e = oi - oj;
        double a = di.y, b = -dj.y, c = Dv.y - e.y, n2 = a * a + b * b;
        if (!(n2 > 1e-6)) continue;
        double l0 = c * a / n2, m0 = c * b / n2, dl = -b, dm = a;
        double Ax = e.x + l0 * di.x - m0 * dj.x, Az = e.z + l0 * di.z - m0 * dj.z;
        double Bx = dl * di.x - dm * dj.x, Bz = dl * di.z - dm * dj.z;
        double qa = Bx * Bx + Bz * Bz, qb = 2 * (Ax * Bx + Az * Bz), qc = Ax * Ax + Az * Az - Dv.x * Dv.x - Dv.z * Dv.z;
        double disc = qb * qb - 4 * qa * qc;
        if (!(disc >= 0) || !(qa > 1e-9)) continue;
        double sq = std::sqrt(disc);
        for (int sg = -1; sg <= 1; sg += 2) {
          double s = (-qb + sg * sq) / (2 * qa);
          double lam = l0 + s * dl, mu = m0 + s * dm;
          if (!(lam > 0.3 && mu > 0.3 && lam < 15 && mu < 15)) continue;
          V3 v = e + di * lam - dj * mu;
          double yaw = std::atan2(v.x, v.z) - std::atan2(Dv.x, Dv.z);
          double cy = std::cos(yaw), sy = std::sin(yaw);
          V3 t = oi + di * lam - RyMul(cy, sy, S[ka]);
          H.push_back({yaw, t.x, t.y, t.z});
        }
      }
    }
}

// Support counts per (hypothesis, station); a ray counts for the station it is most in front of and nearest to.
void Solver::BatchSupport(const std::vector<X4> &H, const std::vector<V3> &S, const std::vector<V3> &Z, const Rays &r,
                          const std::vector<int> &idx, double gate, std::vector<int> &out) const {
  size_t K = S.size();
  out.assign(H.size() * K, 0);
  double cg = std::cos(gate / kDeg);
  std::vector<V3> P(K), Zq(K);
  std::vector<double> cs(K);
  std::vector<char> fr(K);
  for (size_t h = 0; h < H.size(); h++) {
    double c = std::cos(H[h][0]), s = std::sin(H[h][0]);
    V3 t{H[h][1], H[h][2], H[h][3]};
    for (size_t k = 0; k < K; k++) { P[k] = RyMul(c, s, S[k]) + t; Zq[k] = RyMul(c, s, Z[k]); }
    int *o = &out[h * K];
    for (int n : idx) {
      int best = 0;
      double bv = -kInf;
      for (size_t k = 0; k < K; k++) {
        V3 U = P[k] - r.O[n];
        double nn = norm(U);
        cs[k] = dot(U, r.D[n]) / nn;
        fr[k] = dot(U, Zq[k]) > 0.2 * nn;
        double v = fr[k] ? cs[k] : -2;
        if (v > bv) { bv = v; best = (int)k; }
      }
      if (cs[best] > cg && fr[best] && (r.A.empty() || FromStation(r.A[n], P[best], r.O[n], dot_))) o[best]++;
    }
  }
}

bool Solver::Starved(const Rays &r) const {
  if (dim_dots_) return !r.B.empty();
  size_t nb = 0;
  for (char b : r.B) nb += b != 0;
  return !r.B.empty() && r.size() >= kStarvedMin && nb * kStarvedRatio < r.size();
}

Rays Solver::Bright(const Rays &r) const {
  size_t nb = 0;
  for (char b : r.B) nb += b != 0;
  if (r.B.empty() || nb == r.size() || Starved(r)) return r;
  Rays o;
  for (size_t n = 0; n < r.size(); n++) {
    if (!r.B[n]) continue;
    o.T.push_back(r.T[n]); o.G.push_back(r.G[n]); o.O.push_back(r.O[n]); o.D.push_back(r.D[n]);
    o.C.push_back(r.C[n]); o.B.push_back(1); o.A.push_back(r.A[n]);
  }
  return o;
}

// One ray per cell (head 5 cm, direction about 2 deg): a lamp seen from a still head gives few rays; consensus counts
// parallax.
Rays Solver::Thin(const Rays &r) {
  std::unordered_map<CellKey, size_t, CellHash> first;
  std::vector<size_t> keep;
  for (size_t n = 0; n < r.size(); n++)
    if (first.emplace(KeyOf(r.O[n], r.D[n]), n).second) keep.push_back(n);
  Rays o;
  for (size_t n : keep) {
    o.T.push_back(r.T[n]); o.O.push_back(r.O[n]); o.D.push_back(r.D[n]);
    if (!r.B.empty()) o.B.push_back(r.B[n]);
    if (!r.A.empty()) o.A.push_back(r.A[n]);
  }
  return o;
}

static int SecondBest(const int *c, size_t K) {  // Score without the best station
  if (K < 2) return 0;
  int best = 0, sum = 0;
  for (size_t k = 0; k < K; k++) { sum += c[k]; best = std::max(best, c[k]); }
  return sum - best;
}

// The best hypothesis on the last ACQ_WIN s (ACQ_COLD s before the first alignment): bs thinned support, tight its
// sightings within TIGHT_DEG.
bool Solver::Acquire(double now, X4 &best, int &bs, int &tight) {
  std::vector<std::string> keys;
  std::vector<V3> S, Z;
  Stations(keys, S, Z);
  refused_sa_ = refused_tight_ = -1;
  Rays all = GetRays(std::max(now - (has_x_ ? ACQ_WIN : ACQ_COLD), since_)), r = Bright(all);
  acq_dim_ = r.size() == all.size() && std::count(all.B.begin(), all.B.end(), 0) > 0;
  if (S.size() < 2 || r.size() < kAcqMinRays) return false;
  Rays t = Thin(r);
  std::vector<X4> H;
  Hypotheses(t, S, H);
  std::vector<X4> cand;
  if (has_acq_x_) cand.push_back(acq_x_);
  size_t K = S.size();
  if (!H.empty()) {
    std::vector<int> sub(t.size());
    for (size_t i = 0; i < sub.size(); i++) sub[i] = (int)i;
    size_t ns = std::min<size_t>(t.size(), 400);
    for (size_t i = 0; i < ns; i++) {  // partial Fisher-Yates: a random subset without replacement
      std::uniform_int_distribution<size_t> u(i, sub.size() - 1);
      std::swap(sub[i], sub[u(rng_)]);
    }
    sub.resize(ns);
    std::vector<int> c1;
    BatchSupport(H, S, Z, t, sub, 1.5, c1);
    std::vector<size_t> ord(H.size());
    for (size_t i = 0; i < ord.size(); i++) ord[i] = i;
    size_t n1 = std::min<size_t>(40, ord.size());
    std::partial_sort(ord.begin(), ord.begin() + n1, ord.end(),
                      [&](size_t a, size_t b) { return SecondBest(&c1[a * K], K) > SecondBest(&c1[b * K], K); });
    std::vector<X4> top;
    for (size_t i = 0; i < n1; i++) top.push_back(H[ord[i]]);
    std::vector<int> every(t.size()), c2;
    for (size_t i = 0; i < every.size(); i++) every[i] = (int)i;
    BatchSupport(top, S, Z, t, every, 1.5, c2);
    std::vector<size_t> o2(top.size());
    for (size_t i = 0; i < o2.size(); i++) o2[i] = i;
    size_t n2 = std::min<size_t>(5, o2.size());
    std::partial_sort(o2.begin(), o2.begin() + n2, o2.end(),
                      [&](size_t a, size_t b) { return SecondBest(&c2[a * K], K) > SecondBest(&c2[b * K], K); });
    for (size_t i = 0; i < n2; i++) cand.push_back(top[o2[i]]);
  }
  bs = -1;
  int best_tight = -1;  // the best one's sightings within TIGHT_DEG at all stations together
  bool have = false;
  bool refusing = now < refused_until_;
  for (X4 x : cand) {
    for (double gate : {1.5, 0.6}) {
      FitR f = Fit(x, S, Z, r, now, gate, nullptr);
      if (!f.ok) break;
      x = f.x;
    }
    std::vector<int> c, ct;
    Support(x, S, Z, t, INLIER, c);
    Support(x, S, Z, t, TIGHT_DEG, ct);
    int sc = Score(c), all_tight = 0;
    for (int n : ct) all_tight += n;
    if (refusing && Apart(x, refused_x_, S) < kRefuseNear) {  // Realign: the best candidate outside the refused one
      if (sc > refused_sa_) {
        refused_sa_ = sc;
        refused_tight_ = Score(ct);
        refused_best_ = x;
      }
      continue;
    }
    if (sc > bs || (sc == bs && all_tight > kAcqTieTight * best_tight)) {
      best = x;
      bs = sc;
      best_tight = all_tight;
      have = true;
    }
  }
  if (!have || (refusing && refused_sa_ > bs)) return false;  // Realign: another candidate needs the refused one's support
  CheckMirror(best, bs, S, Z, r, t, now);
  if (acq_wait_) return false;
  acq_x_ = best; has_acq_x_ = true;
  std::vector<int> c;
  Support(best, S, Z, t, TIGHT_DEG, c);
  tight = Score(c);
  return true;
}

bool Solver::OnLamp(const X4 &x, const Rays &r, std::string &which) const {
  std::vector<std::string> keys;
  std::vector<V3> S, Z, P, Zq;
  Stations(keys, S, Z);
  Predict(x, S, Z, P, Zq);
  std::vector<int> fit(S.size(), 0), big(S.size(), 0);
  for (size_t n = 0; n < r.size(); n++) {
    int k;
    double a;
    Nearest(P, Zq, r.O[n], r.D[n], k, a);
    if (a < INLIER) (FromStation(r.A[n], P[k], r.O[n], dot_) ? fit : big)[k]++;
  }
  for (size_t k = 0; k < S.size(); k++)
    if (big[k] > kLampBeat * fit[k] + kLampBeatMargin) { which = keys[k]; return true; }
  return false;
}

int Solver::ThinnedScore(const X4 &x, double now) {
  std::vector<std::string> keys;
  std::vector<V3> S, Z;
  Stations(keys, S, Z);
  Rays t = Thin(Bright(GetRays(std::max(now - ACQ_WIN, since_))));
  if (!t.size()) return 0;
  std::vector<int> c;
  Support(x, S, Z, t, INLIER, c);
  return Score(c);
}

}  // namespace lhsync
