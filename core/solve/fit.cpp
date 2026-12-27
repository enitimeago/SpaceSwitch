// The alignment fit: prediction, nearest station, support, head cells, the Gauss-Newton fit, YawFit.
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

void Solver::Predict(const X4 &x, const std::vector<V3> &S, const std::vector<V3> &Z, std::vector<V3> &P, std::vector<V3> &Zq) {
  double c = std::cos(x[0]), s = std::sin(x[0]);
  V3 t{x[1], x[2], x[3]};
  P.resize(S.size()); Zq.resize(S.size());
  for (size_t k = 0; k < S.size(); k++) { P[k] = RyMul(c, s, S[k]) + t; Zq[k] = RyMul(c, s, Z[k]); }
}

// The station nearest to a ray by angle (deg); inf when the head is behind every station.
void Solver::Nearest(const std::vector<V3> &P, const std::vector<V3> &Zq, V3 o, V3 d, int &k, double &a) {
  k = 0; a = kInf;
  for (size_t j = 0; j < P.size(); j++) {
    V3 U = P[j] - o;
    double n = norm(U);
    double ang = kInf;
    if (dot(U, Zq[j]) >= 0.2 * n) {
      double c = dot(U, d) / n;
      ang = std::acos(c < -1 ? -1 : c > 1 ? 1 : c) * kDeg;
    }
    if (ang < a) { a = ang; k = (int)j; }
  }
}

void Solver::Support(const X4 &x, const std::vector<V3> &S, const std::vector<V3> &Z, const Rays &r, double gate,
                     std::vector<int> &cnt) const {
  std::vector<V3> P, Zq;
  Predict(x, S, Z, P, Zq);
  cnt.assign(S.size(), 0);
  for (size_t n = 0; n < r.size(); n++) {
    int k; double a;
    Nearest(P, Zq, r.O[n], r.D[n], k, a);
    if (a < gate && (r.A.empty() || FromStation(r.A[n], P[k], r.O[n], dot_))) cnt[k]++;
  }
}

// The support of an alignment: the sum of every station's support but the best seen one's (yaw needs two stations).
int Solver::Score(const std::vector<int> &c) {
  if (c.size() < 2) return 0;
  int best = 0, sum = 0;
  for (int n : c) { sum += n; best = std::max(best, n); }
  return sum - best;
}

void Solver::Cells(const Rays &r, const std::vector<char> &use, std::vector<int> &cnt) {
  std::unordered_map<CellKey, int, CellHash> m;
  for (size_t n = 0; n < r.size(); n++)
    if (use[n]) m[KeyOf(r.O[n], r.D[n])]++;
  cnt.assign(r.size(), 0);
  for (size_t n = 0; n < r.size(); n++)
    if (use[n]) cnt[n] = m[KeyOf(r.O[n], r.D[n])];
}

// Robust fit: soft-L1 loss on the sightings, quadratic prior rows; sightings go to the nearest station under x0; yaw
// turns about the station centroid.
Solver::FitR Solver::Fit(const X4 &x0, const std::vector<V3> &S, const std::vector<V3> &Z, const Rays &r, double now,
                         double gate, const X4 *xa_in, const V3 *pivot, double dim_gate, const V3 *axis,
                         const std::vector<int> *who) {
  FitR out;
  std::vector<V3> P, Zq;
  Predict(x0, S, Z, P, Zq);
  std::vector<char> use(r.size(), 0);
  std::vector<int> kk(r.size(), 0);
  int m = 0;
  for (size_t n = 0; n < r.size(); n++) {
    double a;
    if (who) {
      if ((*who)[n] < 0) continue;
      kk[n] = (*who)[n];
      use[n] = 1; m++;
      continue;
    }
    Nearest(P, Zq, r.O[n], r.D[n], kk[n], a);
    if (a < (r.B.empty() || r.B[n] ? gate : std::min(gate, dim_gate)) &&
        (r.A.empty() || FromStation(r.A[n], P[kk[n]], r.O[n], dot_))) { use[n] = 1; m++; }
  }
  out.n = m;
  if (m < 15) return out;
  std::vector<int> cnt;
  Cells(r, use, cnt);
  struct Row { int k; V3 o, d; double sw; };
  std::vector<Row> rows;
  rows.reserve(m);
  for (size_t n = 0; n < r.size(); n++)
    if (use[n]) rows.push_back({kk[n], r.O[n], r.D[n], std::sqrt(std::exp(-(now - r.T[n]) / TAU) / cnt[n])});
  const X4 xa = xa_in ? *xa_in : x0;
  V3 c;
  for (auto &s : S) c += s;
  c = c * (1.0 / S.size());
  V3 cq = Ry(x0[0]) * c + V3{x0[1], x0[2], x0[3]};
  V3 cqa = Ry(xa[0]) * c + V3{xa[1], xa[2], xa[3]};
  std::vector<V3> Sc(S.size());  // about the centroid; with a pivot, about the pivot (pc: the pivot about the centroid)
  for (size_t k = 0; k < S.size(); k++) Sc[k] = S[k] - (pivot ? *pivot : c);
  const V3 pc = pivot ? *pivot - c : V3{};
  if (!pivot) axis = nullptr;
  const int np = pivot ? (axis ? 5 : 6) : 4;
  const double f = FSCALE;
  const size_t nrob = rows.size() * 3, nr = nrob + (pivot ? (axis ? 1 : 2) : 4);

  auto res = [&](const double *y, std::vector<double> &rv) {
    rv.resize(nr);
    double cy = std::cos(y[0]), sy = std::sin(y[0]);
    V3 sh = cq + V3{y[1], y[2], y[3]};
    M3 Rt;
    if (pivot) Rt = axis ? Tilt(y[4] * axis->x, y[4] * axis->z) : Tilt(y[4], y[5]);
    for (size_t i = 0; i < rows.size(); i++) {
      const Row &w = rows[i];
      V3 U = RyMul(cy, sy, pivot ? pc + Rt * Sc[w.k] : Sc[w.k]) + sh - w.o;
      U = U * (1 / norm(U));
      V3 e = cross(U, w.d) * w.sw;
      rv[3 * i] = e.x; rv[3 * i + 1] = e.y; rv[3 * i + 2] = e.z;
    }
    if (pivot) {
      rv[nrob] = f * y[4] / SIG_LEVEL;
      if (!axis) rv[nrob + 1] = f * y[5] / SIG_LEVEL;
      return;
    }
    rv[nrob] = f * Wrap(y[0] - xa[0]) / SIG_YAW;
    rv[nrob + 1] = f * (sh.x - cqa.x) / SIG_T;
    rv[nrob + 2] = f * (sh.y - cqa.y) / SIG_T;
    rv[nrob + 3] = f * (sh.z - cqa.z) / SIG_T;
  };
  auto cost = [&](const std::vector<double> &rv) {
    double s = 0;
    for (size_t i = 0; i < nrob; i++) { double z = rv[i] / f; s += 2 * f * f * (std::sqrt(1 + z * z) - 1); }
    for (size_t i = nrob; i < nr; i++) s += rv[i] * rv[i];
    return s;
  };
  auto jac = [&](const double *y, std::vector<double> &J) {  // central differences, row-major nr x np
    J.assign(nr * np, 0);
    std::vector<double> rp, rm;
    for (int j = 0; j < np; j++) {
      double h = 1e-7, yp[kMaxDof], ym[kMaxDof];
      memcpy(yp, y, sizeof yp); memcpy(ym, y, sizeof ym);
      yp[j] += h; ym[j] -= h;
      res(yp, rp); res(ym, rm);
      for (size_t i = 0; i < nr; i++) J[i * np + j] = (rp[i] - rm[i]) / (2 * h);
    }
  };

  double y[kMaxDof] = {x0[0], 0, 0, 0, 0, 0};
  std::vector<double> rv, J, rn;
  res(y, rv);
  double cst = cost(rv), lam = 1e-3;
  for (int it = 0; it < 100; it++) {
    jac(y, J);
    double A[kMaxDof][kMaxDof] = {}, g[kMaxDof] = {};
    for (size_t i = 0; i < nr; i++) {
      double w = 1;
      if (i < nrob) { double z = rv[i] / f; w = 1 / std::sqrt(1 + z * z); }  // IRLS weight of soft-L1
      const double *Ji = &J[i * np];
      for (int a = 0; a < np; a++) {
        g[a] += w * Ji[a] * rv[i];
        for (int b = 0; b < np; b++) A[a][b] += w * Ji[a] * Ji[b];
      }
    }
    bool moved = false, done = false;
    for (int tries = 0; tries < 20; tries++) {
      double Al[kMaxDof][kMaxDof], ng[kMaxDof], d[kMaxDof];
      for (int a = 0; a < np; a++) {
        for (int b = 0; b < np; b++) Al[a][b] = A[a][b];
        Al[a][a] += lam * std::max(A[a][a], 1e-12);
        ng[a] = -g[a];
      }
      if (!Solve(Al, ng, d, np)) { lam *= 10; continue; }
      double yn[kMaxDof], step = 0;
      memcpy(yn, y, sizeof yn);
      for (int a = 0; a < np; a++) yn[a] += d[a];
      res(yn, rn);
      double cn = cost(rn);
      if (cn <= cst) {
        for (int a = 0; a < np; a++) step += std::fabs(d[a]);
        done = step < 1e-11 || cst - cn <= 1e-14 * std::max(cst, 1e-30);
        memcpy(y, yn, sizeof y);
        rv.swap(rn);
        cst = cn;
        lam = std::max(lam / 3, 1e-9);
        moved = true;
        break;
      }
      lam *= 4;
      if (lam > 1e12) break;
    }
    if (!moved || done) break;
  }
  // Conditioning: the loss-scaled Jacobian of the sighting rows ((1+z)^-3/2 for soft-L1), per-DOF scale / SIG_R.
  jac(y, J);
  double H[kMaxDof][kMaxDof] = {};
  const double sc[kMaxDof] = {COND_YAW, COND_T, COND_T, COND_T, COND_LEVEL, COND_LEVEL};
  for (size_t i = 0; i < nrob; i++) {
    double z = rv[i] / f, w = std::pow(1 + z * z, -1.5);
    const double *Ji = &J[i * np];
    for (int a = 0; a < np; a++)
      for (int b = 0; b < np; b++) H[a][b] += w * Ji[a] * Ji[b] * sc[a] * sc[b] / (SIG_R * SIG_R);
  }
  out.cond = MinEig(H, np) >= 1.0;
  if (pivot) out.tilt = axis ? Tilt(y[4] * axis->x, y[4] * axis->z) : Tilt(y[4], y[5]);
  if (axis) out.theta = y[4];
  double yaw = Wrap(y[0]);
  V3 t = cq + V3{y[1], y[2], y[3]} - Ry(yaw) * c;
  out.x = {yaw, t.x, t.y, t.z};
  out.ok = true;
  return out;
}

// Yaw and translation taking the points S onto Q, least squares.
X4 YawFit(const std::vector<V3> &S, const std::vector<V3> &Q) {
  V3 ms, mq;
  for (size_t i = 0; i < S.size(); i++) { ms += S[i]; mq += Q[i]; }
  ms = ms * (1.0 / S.size()); mq = mq * (1.0 / S.size());
  double sn = 0, cs = 0;
  for (size_t i = 0; i < S.size(); i++) {
    V3 a = S[i] - ms, b = Q[i] - mq;
    sn += a.z * b.x - a.x * b.z;
    cs += a.z * b.z + a.x * b.x;
  }
  double yaw = std::atan2(sn, cs);
  V3 t = mq - Ry(yaw) * ms;
  return {yaw, t.x, t.y, t.z};
}

}  // namespace lhsync
