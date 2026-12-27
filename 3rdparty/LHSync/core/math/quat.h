// Quaternions (w x y z).
#pragma once
#include <cmath>

#include "core/math/mat.h"
#include "core/math/vec.h"

namespace lhsync {

struct Quat {
  double w = 1, x = 0, y = 0, z = 0;
};
inline Quat operator*(const Quat &a, const Quat &b) {
  return {a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z, a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
          a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x, a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w};
}
// Rotation matrix of q0 after normalisation of q0.
inline M3 ToM3(const Quat &q0) {
  double n = std::sqrt(q0.w * q0.w + q0.x * q0.x + q0.y * q0.y + q0.z * q0.z);
  double w = q0.w / n, x = q0.x / n, y = q0.y / n, z = q0.z / n;
  M3 r;
  r.m[0][0] = 1 - 2 * (y * y + z * z); r.m[0][1] = 2 * (x * y - z * w); r.m[0][2] = 2 * (x * z + y * w);
  r.m[1][0] = 2 * (x * y + z * w); r.m[1][1] = 1 - 2 * (x * x + z * z); r.m[1][2] = 2 * (y * z - x * w);
  r.m[2][0] = 2 * (x * z - y * w); r.m[2][1] = 2 * (y * z + x * w); r.m[2][2] = 1 - 2 * (x * x + y * y);
  return r;
}
// Unit quaternion of a rotation matrix.
inline Quat ToQuat(const M3 &R) {
  const auto &m = R.m;
  double tr = m[0][0] + m[1][1] + m[2][2];
  Quat q;
  if (tr > 0) {
    double s = std::sqrt(tr + 1.0) * 2;
    q = {0.25 * s, (m[2][1] - m[1][2]) / s, (m[0][2] - m[2][0]) / s, (m[1][0] - m[0][1]) / s};
  } else if (m[0][0] > m[1][1] && m[0][0] > m[2][2]) {
    double s = std::sqrt(1.0 + m[0][0] - m[1][1] - m[2][2]) * 2;
    q = {(m[2][1] - m[1][2]) / s, 0.25 * s, (m[0][1] + m[1][0]) / s, (m[0][2] + m[2][0]) / s};
  } else if (m[1][1] > m[2][2]) {
    double s = std::sqrt(1.0 + m[1][1] - m[0][0] - m[2][2]) * 2;
    q = {(m[0][2] - m[2][0]) / s, (m[0][1] + m[1][0]) / s, 0.25 * s, (m[1][2] + m[2][1]) / s};
  } else {
    double s = std::sqrt(1.0 + m[2][2] - m[0][0] - m[1][1]) * 2;
    q = {(m[1][0] - m[0][1]) / s, (m[0][2] + m[2][0]) / s, (m[1][2] + m[2][1]) / s, 0.25 * s};
  }
  double n = std::sqrt(q.w * q.w + q.x * q.x + q.y * q.y + q.z * q.z);
  return {q.w / n, q.x / n, q.y / n, q.z / n};
}
// Rotation vector (rad) of R, and back.
inline V3 RotVec(const M3 &R) {
  Quat q = ToQuat(R);
  const double sg = q.w < 0 ? -1 : 1, n = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z);
  const double k = n > 1e-12 ? 2 * std::atan2(n, sg * q.w) / n * sg : 2;
  return {q.x * k, q.y * k, q.z * k};
}
inline M3 FromRotVec(V3 v) {
  const double a = std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z), k = a > 1e-12 ? std::sin(a / 2) / a : 0.5;
  return ToM3(Quat{std::cos(a / 2), v.x * k, v.y * k, v.z * k});
}
// Spherical interpolation from a (s = 0) to b (s = 1) on the shorter arc; linear above a dot product of 0.9999995.
inline Quat Slerp(Quat a, Quat b, double s) {
  double d = a.w * b.w + a.x * b.x + a.y * b.y + a.z * b.z;
  if (d < 0) { b = {-b.w, -b.x, -b.y, -b.z}; d = -d; }
  double ka, kb;
  if (d > 0.9999995) { ka = 1 - s; kb = s; }
  else {
    double th = std::acos(d), sn = std::sin(th);
    ka = std::sin((1 - s) * th) / sn; kb = std::sin(s * th) / sn;
  }
  Quat q{ka * a.w + kb * b.w, ka * a.x + kb * b.x, ka * a.y + kb * b.y, ka * a.z + kb * b.z};
  double n = std::sqrt(q.w * q.w + q.x * q.x + q.y * q.y + q.z * q.z);
  return {q.w / n, q.x / n, q.y / n, q.z / n};
}
// Angle between two unit quaternions (deg), atan2 form.
inline double QuatDeg(const Quat &a, const Quat &b) {
  double w = a.w * b.w + a.x * b.x + a.y * b.y + a.z * b.z;  // (conj(a) * b).w
  double x = a.w * b.x - a.x * b.w - a.y * b.z + a.z * b.y;
  double y = a.w * b.y + a.x * b.z - a.y * b.w - a.z * b.x;
  double z = a.w * b.z - a.x * b.y + a.y * b.x - a.z * b.w;
  return 2 * std::atan2(std::sqrt(x * x + y * y + z * z), std::fabs(w)) * 57.29577951308232;
}

}  // namespace lhsync
