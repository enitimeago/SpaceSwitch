// Comparisons of two alignments, and the event fields of the lighthouse devices' evidence (Solver::BodyFavours).
#pragma once
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

#include "core/math/mat.h"
#include "core/math/vec.h"
#include "core/solve/alignment.h"
#include "core/util/event.h"

namespace lhsync {

// x turned 180 deg about the vertical through the midpoint of stations a and b (reference frame): their places swap.
inline Alignment Mirror(const Alignment &x, V3 a, V3 b) {
  V3 m = (a + b) * 0.5, d = RyMul(std::cos(x[0]), std::sin(x[0]), V3{2 * m.x, 0, 2 * m.z});
  return {Wrap(x[0] + kPi), x[1] + d.x, x[2] + d.y, x[3] + d.z};
}

// The largest distance (m) between the places two alignments give one station of S.
inline double Apart(const Alignment &a, const Alignment &b, const std::vector<V3> &S) {
  double ca = std::cos(a[0]), sa = std::sin(a[0]), cb = std::cos(b[0]), sb = std::sin(b[0]), far = 0;
  for (const V3 &s : S)
    far = std::max(far, norm(RyMul(ca, sa, s) + V3{a[1], a[2], a[3]} - RyMul(cb, sb, s) - V3{b[1], b[2], b[3]}));
  return far;
}

// Adds a number field when v is finite.
inline void AddNum(std::vector<Field> &f, const char *key, double v, int decimals) {
  if (std::isfinite(v)) f.push_back(FNum(key, v, decimals));
}

// The fields of BodyFavours' evidence: what told ("motion", "place", "disagree"; "none") and the numbers.
inline void AddBody(std::vector<Field> &f, const std::string &how, double da, double db, double ma, double mb) {
  f.push_back(FStr("evidence", how.empty() ? "none" : how));
  AddNum(f, "head_distance_m", da, 1);
  AddNum(f, "other_head_distance_m", db, 1);
  AddNum(f, "motion_corr", ma, 2);
  AddNum(f, "other_motion_corr", mb, 2);
}

}  // namespace lhsync
