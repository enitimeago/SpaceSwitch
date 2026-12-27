#include "core/timing/pose_timing.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <random>

namespace lhsync {

void PoseTiming::Record(double tg, V3 od, V3 dd, double hg, int cam, bool bright, double sr) {
  rec_.push_back({tg, od, dd, hg, cam, bright, (float)sr});
  while (!rec_.empty() && (rec_.front().tg < tg - 120 || rec_.size() > 20000)) rec_.pop_front();
}

bool RefitSlow(X4 &x, const std::vector<V3> &S, const std::vector<V3> &Z, const std::vector<V3> &O,
                      const std::vector<V3> &D, const std::vector<float> &A, double lim) {
  if (S.size() < 2 || O.size() < 30) return false;
  const X4 x0 = x;
  std::vector<V3> P, Zq;
  Solver::Predict(x, S, Z, P, Zq);
  std::vector<int> ks;
  std::vector<size_t> use;
  std::vector<int> per(S.size(), 0);
  for (size_t i = 0; i < O.size(); i++) {
    int k;
    double a;
    Solver::Nearest(P, Zq, O[i], D[i], k, a);
    if (!(a < 1.0) || !FromStation(A[i], P[k], O[i], lim)) continue;
    use.push_back(i);
    ks.push_back(k);
    per[k]++;
  }
  for (int c : per)
    if (c < 10) return false;
  const double r0 = 0.3 / kDeg, c2 = r0 * r0;
  const double sig[4] = {0.5 / kDeg, 0.05, 0.05, 0.05};  // prior scale per parameter (rad, m)
  auto res = [&](const X4 &y, std::vector<V3> &E) {
    std::vector<V3> Py, Zy;
    Solver::Predict(y, S, Z, Py, Zy);
    E.resize(use.size());
    for (size_t j = 0; j < use.size(); j++) {
      V3 U = Py[ks[j]] - O[use[j]];
      E[j] = cross(U * (1 / norm(U)), D[use[j]]);
    }
  };
  std::vector<V3> E, Ep, Em;
  for (int it = 0; it < 10; it++) {
    res(x, E);
    double H[4][4] = {}, g[4] = {};
    std::vector<double> w(E.size());
    for (size_t j = 0; j < E.size(); j++) w[j] = 1 / (1 + dot(E[j], E[j]) / c2);
    std::vector<std::array<V3, 4>> J(E.size());
    for (int q = 0; q < 4; q++) {
      const double h = q == 0 ? 1e-6 : 1e-5;
      X4 xp = x, xm = x;
      xp[q] += h;
      xm[q] -= h;
      res(xp, Ep);
      res(xm, Em);
      for (size_t j = 0; j < E.size(); j++) J[j][q] = (Ep[j] - Em[j]) * (1 / (2 * h));
    }
    for (size_t j = 0; j < E.size(); j++)
      for (int a = 0; a < 4; a++) {
        g[a] += w[j] * dot(J[j][a], E[j]);
        for (int b = 0; b < 4; b++) H[a][b] += w[j] * dot(J[j][a], J[j][b]);
      }
    for (int a = 0; a < 4; a++) {
      double pw = c2 / (sig[a] * sig[a]);
      H[a][a] += pw;
      g[a] += pw * (a == 0 ? Wrap(x[0] - x0[0]) : x[a] - x0[a]);
    }
    double dx[4];  // H dx = -g, Gaussian elimination with partial pivoting
    for (int a = 0; a < 4; a++) {
      int p = a;
      for (int b = a + 1; b < 4; b++)
        if (std::fabs(H[b][a]) > std::fabs(H[p][a])) p = b;
      if (std::fabs(H[p][a]) < 1e-18) return false;
      if (p != a) {
        for (int c = 0; c < 4; c++) std::swap(H[a][c], H[p][c]);
        std::swap(g[a], g[p]);
      }
      for (int b = a + 1; b < 4; b++) {
        double f = H[b][a] / H[a][a];
        for (int c = a; c < 4; c++) H[b][c] -= f * H[a][c];
        g[b] -= f * g[a];
      }
    }
    for (int a = 3; a >= 0; a--) {
      double s = -g[a];
      for (int c = a + 1; c < 4; c++) s -= H[a][c] * dx[c];
      dx[a] = s / H[a][a];
    }
    for (int a = 0; a < 4; a++) x[a] += dx[a];
    if (std::fabs(dx[0]) < 1e-7 && std::fabs(dx[1]) + std::fabs(dx[2]) + std::fabs(dx[3]) < 1e-5) break;
  }
  return std::isfinite(x[0] + x[1] + x[2] + x[3]);
}

// Pose time of a sighting: frame grid point minus the pose delay.
bool PoseTiming::Estimate(const PoseHistory &poses, const X4 &x, const std::vector<V3> &S, const std::vector<V3> &Z, double cur,
                      bool wide, double &best, int &n, Split &sp, double lim) {
  bool edge = false;
  if (Search(poses, x, S, Z, cur, wide, best, n, sp, edge, lim)) return true;
  return !wide && edge && Search(poses, x, S, Z, cur, true, best, n, sp, edge, lim);
}

bool PoseTiming::Search(const PoseHistory &poses, const X4 &x, const std::vector<V3> &S, const std::vector<V3> &Z, double cur,
                    bool wide, double &best, int &n, Split &sp, bool &edge, double lim) {
  const double nan = std::numeric_limits<double>::quiet_NaN();
  sp = {nan, nan, 0, 0, nan};
  edge = false;
  n = 0;
  if (rec_.empty() || S.size() < 2) return false;
  double lo = wide ? -0.04 : cur - 0.015, hi = wide ? 0.10 : cur + 0.015, step = wide ? 0.0025 : 0.001;
  std::vector<const Rec *> fast;
  std::vector<V3> so, sd;
  std::vector<float> sa;
  double newest = rec_.back().tg;
  for (auto &r : rec_) {
    if (r.tg < newest - 120) continue;
    double w;
    M3 R; V3 p;
    if (!poses.Speed(r.tg - cur, w)) continue;
    if (w < 10) {
      if (!poses.Still(r.tg - cur) && poses.At(r.tg - cur, R, p)) {
        so.push_back(p + R * r.od);
        sd.push_back(R * r.dd);
        sa.push_back(r.sr);
      }
      continue;
    }
    if (w < 15 || w > 150) continue;
    if (!poses.At(r.tg - lo, R, p) || !poses.At(r.tg - hi, R, p)) continue;
    fast.push_back(&r);
  }
  X4 xs = x;
  if (!RefitSlow(xs, S, Z, so, sd, sa, lim)) return false;
  std::vector<V3> P, Zq;
  Solver::Predict(xs, S, Z, P, Zq);
  // Sightings within kNearDeg of a station and from a source no larger than a station dot.
  std::vector<const Rec *> near;
  for (const Rec *r : fast) {
    M3 R; V3 p;
    if (!poses.At(r->tg - cur, R, p)) continue;
    int k; double a;
    Solver::Nearest(P, Zq, p + R * r->od, R * r->dd, k, a);
    if (std::isfinite(a) && a < kNearDeg && FromStation(r->sr, P[k], p + R * r->od, lim)) near.push_back(r);
  }
  fast.swap(near);
  n = (int)fast.size();
  if (n < (wide ? kTimingFirstN : kTimingNextN)) return false;
  // Robust angular error of each sighting at each tried delay; turn direction about +y (1 left, -1 right, 0 neither).
  std::vector<double> es;
  for (double e = lo; e <= hi + 1e-9; e += step) es.push_back(e);
  const size_t m = es.size();
  const double s2 = 0.3 * 0.3;
  std::vector<double> cost(fast.size() * m);
  std::vector<int> way(fast.size(), 0);
  for (size_t i = 0; i < fast.size(); i++) {
    const Rec *r = fast[i];
    Quat qa, qb;
    V3 pa, pb;
    if (poses.AtQ(r->tg - cur - 0.02, qa, pa) && poses.AtQ(r->tg - cur + 0.02, qb, pb)) {
      Quat d = qb * Quat{qa.w, -qa.x, -qa.y, -qa.z};  // rotation over 0.04 s, headset space
      double yaw = 2 * std::asin(std::max(-1.0, std::min(1.0, d.w < 0 ? -d.y : d.y))) * kDeg / 0.04;  // deg/s
      way[i] = yaw > kTimingTurn ? 1 : yaw < -kTimingTurn ? -1 : 0;
    }
    for (size_t j = 0; j < m; j++) {
      M3 R; V3 p;
      double &c = cost[i * m + j];
      if (!poses.At(r->tg - es[j], R, p)) { c = 1; continue; }
      int k; double a;
      Solver::Nearest(P, Zq, p + R * r->od, R * r->dd, k, a);
      c = std::isfinite(a) ? a * a / (a * a + s2) : 1;
    }
  }
  // Minimum of the summed error curve of the sightings turning one way (1 left, -1 right, 0 all).
  auto at = [&](const std::vector<double> &cs, size_t &i) {  // parabolic interpolation about the lowest point
    i = std::min_element(cs.begin(), cs.end()) - cs.begin();
    if (i == 0 || i + 1 == m) return es[i];
    double c0 = cs[i - 1], c1 = cs[i], c2 = cs[i + 1], den = c0 - 2 * c1 + c2;
    double sh = den > 0 ? 0.5 * (c0 - c2) / den : 0;
    return es[i] + std::max(-1.0, std::min(1.0, sh)) * step;
  };
  auto minimum = [&](int w, double &b, int &k) {
    std::vector<double> cs(m, 0.0);
    k = 0;
    for (size_t i = 0; i < fast.size(); i++)
      if (!w || way[i] == w) {
        k++;
        for (size_t j = 0; j < m; j++) cs[j] += cost[i * m + j];
      }
    if (k < (wide ? kTimingFirstN : kTimingNextN) / (w ? 4 : 1)) return false;
    size_t i;
    b = at(cs, i);
    if (i == 0 || i + 1 == m) { edge = true; return false; }
    double mx = *std::max_element(cs.begin(), cs.end());
    return mx - cs[i] > 0.05 * mx;
  };
  // The estimate is the mean of the left-turn and right-turn minima.
  int k0;
  bool all = minimum(0, best, k0), l = minimum(1, sp.left, sp.nl), r = minimum(-1, sp.right, sp.nr);
  if (!all || !l || !r) {
    sp.left = sp.right = nan;
    return false;
  }
  if (std::fabs(sp.left - sp.right) > kTimingSplit) return false;
  best = (sp.left + sp.right) / 2;
  // kTimingBoot resamples, each turn direction drawn with replacement; spread of their means from 5 % to 95 %.
  std::vector<size_t> L, Rt;
  for (size_t i = 0; i < fast.size(); i++)
    if (way[i]) (way[i] > 0 ? L : Rt).push_back(i);
  std::mt19937 rng(1);
  std::vector<double> bs;
  for (int b = 0; b < kTimingBoot; b++) {
    double side[2];
    for (int s = 0; s < 2; s++) {
      const std::vector<size_t> &I = s ? Rt : L;
      std::uniform_int_distribution<size_t> u(0, I.size() - 1);
      std::vector<double> cs(m, 0.0);
      for (size_t k = 0; k < I.size(); k++) {
        const double *c = &cost[I[u(rng)] * m];
        for (size_t j = 0; j < m; j++) cs[j] += c[j];
      }
      size_t i;
      side[s] = at(cs, i);
    }
    bs.push_back((side[0] + side[1]) / 2);
  }
  std::sort(bs.begin(), bs.end());
  sp.ci = bs[bs.size() * 95 / 100] - bs[bs.size() * 5 / 100];
  return sp.ci <= kTimingCI;
}

}  // namespace lhsync
