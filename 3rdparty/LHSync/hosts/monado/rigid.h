// Rigid transforms of the Monado host: rotation q, then translation p. a * b applies b first.
#pragma once
#include <cmath>

#include "core/math/quat.h"
#include "core/math/vec.h"

namespace lhsync {
namespace monado {

struct Rigid {
  Quat q;
  V3 p;  // m
};

inline Quat Conj(const Quat &q) { return Quat{q.w, -q.x, -q.y, -q.z}; }

// q * v * conj(q) for a unit q.
inline V3 Rotate(const Quat &q, V3 v) {
  V3 u{q.x, q.y, q.z};
  V3 c = cross(u, v);
  V3 d = cross(u, c);
  return V3{v.x + 2 * (q.w * c.x + d.x), v.y + 2 * (q.w * c.y + d.y), v.z + 2 * (q.w * c.z + d.z)};
}

inline Quat Normalized(const Quat &q) {
  double n = std::sqrt(q.w * q.w + q.x * q.x + q.y * q.y + q.z * q.z);
  if (!(n > 0)) return Quat();
  return Quat{q.w / n, q.x / n, q.y / n, q.z / n};
}

inline Rigid operator*(const Rigid &a, const Rigid &b) { return Rigid{a.q * b.q, a.p + Rotate(a.q, b.p)}; }

inline Rigid Inverse(const Rigid &a) {
  Quat c = Conj(a.q);
  return Rigid{c, Rotate(c, a.p * -1.0)};
}

// true when a and b differ by more than move_m in position or more than turn_deg in orientation.
inline bool Moved(const Rigid &a, const Rigid &b, double move_m, double turn_deg) {
  return norm(a.p - b.p) > move_m || QuatDeg(Normalized(a.q), Normalized(b.q)) > turn_deg;
}

inline bool Finite(const Rigid &r) {
  return std::isfinite(r.p.x + r.p.y + r.p.z + r.q.w + r.q.x + r.q.y + r.q.z);
}

}  // namespace monado
}  // namespace lhsync
