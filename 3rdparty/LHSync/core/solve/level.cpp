// The camera level: a tilt of the reference frame fitted from the sightings.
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

// The 4-DOF fit with the stations also tilted about pivot, on the same sightings.
bool Solver::Level(V3 pivot, LevelR &out) {
  if (!has_x_) return false;
  std::vector<std::string> keys;
  std::vector<V3> S0, Z0;
  Stations(keys, S0, Z0);
  if ((int)S0.size() < LEVEL_STATIONS) return false;
  const double now = seen_;
  Rays r = GetRays(std::max(now - WIN, since_));
  X4 x = x_;
  M3 L;
  std::vector<V3> S(S0.size()), Z(Z0.size());
  auto level = [&] {
    for (size_t k = 0; k < S0.size(); k++) { S[k] = pivot + L * (S0[k] - pivot); Z[k] = L * Z0[k]; }
  };
  FitR f;
  // Above about 5 deg of tilt the 4-DOF fit holds two stations and misses the others by more than 6 deg. The first gate
  // takes those in.
  for (double gate : {16.0, 6.0, GATE, 0.6}) {
    level();
    f = Fit(x, S, Z, r, now, gate, nullptr, &pivot, DimGate());
    if (!f.ok) return false;
    x = f.x;
    L = f.tilt * L;
  }
  if (!f.cond) return false;
  level();
  std::vector<int> cells;
  Support(x, S, Z, Thin(r), INLIER, cells);
  int held = 0;
  for (int c : cells) held += c >= LEVEL_CELLS;
  std::vector<V3> P, Zq;
  Predict(x, S, Z, P, Zq);
  std::vector<double> in;
  for (size_t n = 0; n < r.size(); n++) {
    int k; double a;
    Nearest(P, Zq, r.O[n], r.D[n], k, a);
    if (a < INLIER) in.push_back(a);
  }
  if (held < LEVEL_STATIONS || in.empty()) return false;
  double med = Median(in);
  if (med > LEVEL_MED) return false;
  std::vector<V3> ts;  // the tilt step of each time slice, rotation vector (rad)
  double t0 = r.T.front(), t1 = r.T.back();
  for (int q = 0; q < LEVEL_SLICES; q++) {
    double a = t0 + (t1 - t0) * q / LEVEL_SLICES, b = t0 + (t1 - t0) * (q + 1) / LEVEL_SLICES;
    Rays s;
    for (size_t n = 0; n < r.size(); n++)
      if (r.T[n] >= a && (r.T[n] < b || q == LEVEL_SLICES - 1)) {
        s.T.push_back(r.T[n]); s.G.push_back(r.G[n]); s.O.push_back(r.O[n]); s.D.push_back(r.D[n]);
        s.C.push_back(r.C[n]); s.B.push_back(r.B[n]); s.A.push_back(r.A[n]);
      }
    if (s.size() < LEVEL_SLICE_RAYS) continue;
    FitR g = Fit(x, S, Z, s, now, 0.6, nullptr, &pivot, DimGate());
    if (!g.ok) continue;
    const M3 &R = g.tilt;
    ts.push_back(V3{R.m[2][1] - R.m[1][2], R.m[0][2] - R.m[2][0], R.m[1][0] - R.m[0][1]} * 0.5);
  }
  if ((int)ts.size() < LEVEL_SLICES_MIN) return false;
  V3 m{};
  for (const V3 &t : ts) m += t;
  m = m * (1.0 / (double)ts.size());
  double v = 0;
  for (const V3 &t : ts) v += dot(t - m, t - m);
  out.x = x;
  out.tilt = L;
  out.stations = held;
  out.med = med;
  out.sd = std::sqrt(v / (double)(ts.size() - 1) / (double)ts.size());
  return true;
}

// Two stations: a tilt about the line through them moves neither; a tilt across it raises one and lowers the other.
bool Solver::LevelAxis(V3 pivot, V3 axis, AxisR &out) {
  if (!has_x_) return false;
  std::vector<std::string> keys;
  std::vector<V3> S0, Z0;
  Stations(keys, S0, Z0);
  if (S0.size() < 2) return false;
  const double now = seen_;
  Rays r = GetRays(std::max(now - WIN, since_));
  if (r.size() < 200) return false;
  auto fit = [&](const Rays &rr, double &th, double *med) {
    X4 x = x_;
    double t = 0;
    std::vector<V3> S(S0.size()), Z(Z0.size());
    for (double gate : {GATE, 0.6}) {
      M3 L = Tilt(t * axis.x, t * axis.z);
      for (size_t k = 0; k < S0.size(); k++) { S[k] = pivot + L * (S0[k] - pivot); Z[k] = L * Z0[k]; }
      FitR f = Fit(x, S, Z, rr, now, gate, nullptr, &pivot, DimGate(), &axis);
      if (!f.ok) return false;
      x = f.x;
      t += f.theta;
    }
    th = t;
    if (med) {  // each station seen from LEVEL_CELLS (head, direction) cells
      M3 L = Tilt(t * axis.x, t * axis.z);
      for (size_t k = 0; k < S0.size(); k++) { S[k] = pivot + L * (S0[k] - pivot); Z[k] = L * Z0[k]; }
      std::vector<int> cells;
      Support(x, S, Z, Thin(rr), INLIER, cells);
      for (int c : cells)
        if (c < LEVEL_CELLS) return false;
      std::vector<V3> P, Zq;
      Predict(x, S, Z, P, Zq);
      std::vector<double> in;
      for (size_t n = 0; n < rr.size(); n++) {
        int k;
        double a;
        Nearest(P, Zq, rr.O[n], rr.D[n], k, a);
        if (a < INLIER) in.push_back(a);
      }
      if (in.empty()) return false;
      *med = Median(in);
    }
    return true;
  };
  if (!fit(r, out.theta, &out.med) || out.med > LEVEL_MED) return false;
  std::vector<double> ts;
  double t0 = r.T.front(), t1 = r.T.back();
  for (int q = 0; q < 4; q++) {
    Rays s;
    for (size_t n = 0; n < r.size(); n++)
      if (r.T[n] >= t0 + (t1 - t0) * q / 4 && r.T[n] < t0 + (t1 - t0) * (q + 1) / 4 + (q == 3 ? 1 : 0)) {
        s.T.push_back(r.T[n]); s.G.push_back(r.G[n]); s.O.push_back(r.O[n]); s.D.push_back(r.D[n]);
        s.C.push_back(r.C[n]); s.B.push_back(r.B[n]); s.A.push_back(r.A[n]);
      }
    double th;
    if (s.size() >= 50 && fit(s, th, nullptr)) ts.push_back(th);
  }
  out.slices = (int)ts.size();
  if (ts.size() < 3) return false;
  double m = 0, v = 0;
  for (double t : ts) m += t;
  m /= ts.size();
  for (double t : ts) v += (t - m) * (t - m);
  out.sd = std::sqrt(v / (ts.size() - 1) / ts.size());
  return true;
}

void Solver::Relevel(const X4 &x) {
  x_ = anchor_ = x;
  has_x_ = has_anchor_ = true;
  has_acq_x_ = false;  // the acquisition candidate belongs to the stations before the level
}

}  // namespace lhsync
