// Row-major 3x3 matrices and rotations.
#pragma once
#include <cmath>

#include "core/math/vec.h"

namespace lhsync {

struct M3 {
  double m[3][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
  V3 col(int c) const { return {m[0][c], m[1][c], m[2][c]}; }
};
inline V3 operator*(const M3 &R, V3 v) {
  return {R.m[0][0] * v.x + R.m[0][1] * v.y + R.m[0][2] * v.z, R.m[1][0] * v.x + R.m[1][1] * v.y + R.m[1][2] * v.z,
          R.m[2][0] * v.x + R.m[2][1] * v.y + R.m[2][2] * v.z};
}
inline M3 operator*(const M3 &a, const M3 &b) {
  M3 r;
  for (int i = 0; i < 3; i++)
    for (int j = 0; j < 3; j++) r.m[i][j] = a.m[i][0] * b.m[0][j] + a.m[i][1] * b.m[1][j] + a.m[i][2] * b.m[2][j];
  return r;
}
// Transpose.
inline M3 T(const M3 &a) {
  M3 r;
  for (int i = 0; i < 3; i++)
    for (int j = 0; j < 3; j++) r.m[i][j] = a.m[j][i];
  return r;
}
// Rotation by a (rad) about +y, the vertical axis.
inline M3 Ry(double a) {
  double c = std::cos(a), s = std::sin(a);
  M3 r;
  r.m[0][0] = c; r.m[0][1] = 0; r.m[0][2] = s;
  r.m[1][0] = 0; r.m[1][1] = 1; r.m[1][2] = 0;
  r.m[2][0] = -s; r.m[2][1] = 0; r.m[2][2] = c;
  return r;
}
// Ry(a) * v with c = cos(a), s = sin(a).
inline V3 RyMul(double c, double s, V3 v) { return {c * v.x + s * v.z, v.y, -s * v.x + c * v.z}; }
// Rotation by |(ax, 0, az)| rad about the horizontal axis along (ax, 0, az). Identity below 1e-15 rad.
inline M3 Tilt(double ax, double az) {
  double th = std::hypot(ax, az);
  M3 r;
  if (th < 1e-15) return r;
  double x = ax / th, z = az / th, c = std::cos(th), s = std::sin(th), k = 1 - c;
  r.m[0][0] = c + k * x * x; r.m[0][1] = -s * z;  r.m[0][2] = k * x * z;
  r.m[1][0] = s * z;         r.m[1][1] = c;       r.m[1][2] = -s * x;
  r.m[2][0] = k * x * z;     r.m[2][1] = s * x;   r.m[2][2] = c + k * z * z;
  return r;
}
// Rotation angle of R (deg), atan2 form.
inline double RotDeg(const M3 &R) {
  double c = (R.m[0][0] + R.m[1][1] + R.m[2][2] - 1) / 2;
  double sx = R.m[2][1] - R.m[1][2], sy = R.m[0][2] - R.m[2][0], sz = R.m[1][0] - R.m[0][1];
  return std::atan2(std::sqrt(sx * sx + sy * sy + sz * sz) / 2, c) * 57.29577951308232;
}
// Angle between +y and R * +y (deg).
inline double TiltDeg(const M3 &R) {
  return std::atan2(std::hypot(R.m[0][1], R.m[2][1]), R.m[1][1]) * 57.29577951308232;
}

}  // namespace lhsync
