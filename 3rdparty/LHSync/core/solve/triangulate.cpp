// Solver::Triangulate: each station's place in headset space from the sightings since the last pose break.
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

// Each station's place from its own sightings (headset space): the point nearest their rays by angle, reweighted (a ray
// kTriSig off counts half).
bool Solver::Triangulate(std::map<std::string, Seen> &out) {
  using namespace triangulate;
  out.clear();
  if (!has_x_) return false;
  std::vector<std::string> keys;
  std::vector<V3> S, Z, P, Zq;
  Stations(keys, S, Z);
  Rays r = GetRays(std::max(seen_ - kKeep, since_));
  Predict(x_, S, Z, P, Zq);
  bool dim = starved_;
  std::vector<std::vector<size_t>> pick(S.size());
  for (size_t n = 0; n < r.size(); n++) {
    if (!r.B[n] && !dim) continue;
    int k;
    double a;
    Nearest(P, Zq, r.O[n], r.D[n], k, a);
    if (a < GATE && FromStation(r.A[n], P[k], r.O[n], dot_)) pick[k].push_back(n);
  }
  for (size_t k = 0; k < S.size(); k++) {
    if (pick[k].size() < 20) continue;
    V3 q = P[k];
    bool ok = true;
    for (int it = 0; it < 10 && ok; it++) {
      M3 A;
      A.m[0][0] = A.m[1][1] = A.m[2][2] = 0;
      double bv[3] = {0, 0, 0};
      for (size_t n : pick[k]) {
        V3 u = q - r.O[n], d = r.D[n];
        double rr = norm(u), ang = std::acos(std::max(-1.0, std::min(1.0, dot(u, d) / rr)));
        if (it >= 2 && ang > kPick) continue;
        double w = 1 / (1 + (ang / kTriSig) * (ang / kTriSig)) / (rr * rr);
        double dv[3] = {d.x, d.y, d.z}, ov[3] = {r.O[n].x, r.O[n].y, r.O[n].z};
        for (int i = 0; i < 3; i++)
          for (int j = 0; j < 3; j++) {
            double pij = (i == j ? 1 : 0) - dv[i] * dv[j];
            A.m[i][j] += w * pij;
            bv[i] += w * pij * ov[j];
          }
      }
      M3 Ai;
      if (!(ok = Inv3(A, Ai))) break;
      q = Ai * V3{bv[0], bv[1], bv[2]};
    }
    if (!ok) continue;
    M3 A;
    A.m[0][0] = A.m[1][1] = A.m[2][2] = 0;
    std::set<std::array<long long, 3>> cells;
    int nin = 0;
    double t0 = 1e300;
    for (size_t n : pick[k]) {
      V3 u = q - r.O[n], d = r.D[n];
      double rr = norm(u), ang = std::acos(std::max(-1.0, std::min(1.0, dot(u, d) / rr)));
      if (ang * kDeg >= kIn) continue;
      double w = 1 / ((kTriSig * rr) * (kTriSig * rr));
      double dv[3] = {d.x, d.y, d.z};
      for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++) A.m[i][j] += w * ((i == j ? 1 : 0) - dv[i] * dv[j]);
      cells.insert({(long long)std::floor(r.O[n].x / kCell), (long long)std::floor(r.O[n].y / kCell),
                    (long long)std::floor(r.O[n].z / kCell)});
      nin++;
      t0 = std::min(t0, r.T[n]);
    }
    M3 C;
    if (nin < 20 || !Inv3(A, C)) continue;
    // And by the scatter of the rays about it when over kTriSig.
    std::vector<double> angs;
    for (size_t n : pick[k]) {
      V3 u = q - r.O[n];
      double ang = std::acos(std::max(-1.0, std::min(1.0, dot(u, r.D[n]) / norm(u))));
      if (ang < kPick) angs.push_back(ang);
    }
    double sig = std::max(kTriSig, Median(angs) / 1.177);  // the median size of a 2D error is 1.177 sigma
    double s = std::max(1.0, (double)nin / cells.size()) * (sig / kTriSig) * (sig / kTriSig);
    for (int i = 0; i < 3; i++)
      for (int j = 0; j < 3; j++) C.m[i][j] *= s;
    out[keys[k]] = {q, C, nin, (int)cells.size(), t0};
  }
  return !out.empty();
}

}  // namespace lhsync
