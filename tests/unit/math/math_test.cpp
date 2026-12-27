#include <cmath>
#include <random>
#include <vector>

#include "core/math/linalg.h"
#include "core/math/mat.h"
#include "core/math/quat.h"
#include "core/math/vec.h"
#include "third_party/doctest/doctest.h"

using namespace lhsync;

namespace {

double MaxDiff(const M3 &a, const M3 &b) {
  double d = 0;
  for (int i = 0; i < 3; i++)
    for (int j = 0; j < 3; j++) d = std::fmax(d, std::fabs(a.m[i][j] - b.m[i][j]));
  return d;
}

Quat RandomQuat(std::mt19937_64 &rng) {
  std::normal_distribution<double> n(0, 1);
  Quat q{n(rng), n(rng), n(rng), n(rng)};
  double l = std::sqrt(q.w * q.w + q.x * q.x + q.y * q.y + q.z * q.z);
  return {q.w / l, q.x / l, q.y / l, q.z / l};
}

}  // namespace

TEST_CASE("vector operations") {
  V3 a{1, 2, 3}, b{-4, 5, 0.5};
  CHECK(dot(a, b) == doctest::Approx(-4 + 10 + 1.5));
  V3 c = cross(a, b);
  CHECK(dot(c, a) == doctest::Approx(0).epsilon(1e-12));
  CHECK(dot(c, b) == doctest::Approx(0).epsilon(1e-12));
  CHECK(norm(V3{3, 4, 12}) == doctest::Approx(13));
  CHECK(a[2] == 3);
  V3 s = a + b * 2;
  CHECK(s.x == -7);
  CHECK(s.y == 12);
  CHECK(s.z == 4);
}

TEST_CASE("Wrap maps to [-pi, pi)") {
  CHECK(Wrap(0) == doctest::Approx(0));
  CHECK(Wrap(kPi) == doctest::Approx(-kPi));
  CHECK(Wrap(3 * kPi + 0.5) == doctest::Approx(-kPi + 0.5));
  CHECK(Wrap(-0.25) == doctest::Approx(-0.25));
  CHECK(kDeg == doctest::Approx(57.29577951308232));
}

TEST_CASE("matrix identities") {
  std::mt19937_64 rng(1);
  for (int k = 0; k < 200; k++) {
    M3 R = ToM3(RandomQuat(rng));
    M3 I;
    CHECK(MaxDiff(R * T(R), I) < 1e-12);
    CHECK(MaxDiff(T(T(R)), R) == 0);
    V3 v{0.3, -1.2, 2.5};
    CHECK(norm(R * v) == doctest::Approx(norm(v)).epsilon(1e-12));
    CHECK(R.col(1).y == R.m[1][1]);
  }
}

TEST_CASE("Ry, RyMul and Tilt") {
  double a = 0.7;
  M3 R = Ry(a);
  V3 v{1, 2, 3};
  V3 r1 = R * v, r2 = RyMul(std::cos(a), std::sin(a), v);
  CHECK(r1.x == doctest::Approx(r2.x));
  CHECK(r1.y == doctest::Approx(r2.y));
  CHECK(r1.z == doctest::Approx(r2.z));
  CHECK(RotDeg(R) == doctest::Approx(a * kDeg));
  CHECK(TiltDeg(R) == doctest::Approx(0).epsilon(1e-12));

  M3 t = Tilt(0.03, -0.04);
  CHECK(TiltDeg(t) == doctest::Approx(0.05 * kDeg));
  CHECK(RotDeg(t) == doctest::Approx(0.05 * kDeg));
  CHECK(MaxDiff(Tilt(0, 0), M3()) == 0);
}

TEST_CASE("quaternion identities") {
  std::mt19937_64 rng(2);
  for (int k = 0; k < 200; k++) {
    Quat a = RandomQuat(rng), b = RandomQuat(rng);
    CHECK(MaxDiff(ToM3(a * b), ToM3(a) * ToM3(b)) < 1e-12);
    Quat back = ToQuat(ToM3(a));
    double d = std::fabs(back.w * a.w + back.x * a.x + back.y * a.y + back.z * a.z);
    CHECK(d == doctest::Approx(1).epsilon(1e-12));
    CHECK(QuatDeg(a, a) == doctest::Approx(0).epsilon(1e-6));
    CHECK(QuatDeg(a, b) == doctest::Approx(RotDeg(T(ToM3(a)) * ToM3(b))).epsilon(1e-9));
    Quat s0 = Slerp(a, b, 0), s1 = Slerp(a, b, 1);
    CHECK(QuatDeg(s0, a) < 1e-6);
    CHECK(QuatDeg(s1, b) < 1e-6);
    Quat h = Slerp(a, b, 0.5);
    CHECK(QuatDeg(a, h) == doctest::Approx(QuatDeg(h, b)).epsilon(1e-9));
  }
}

TEST_CASE("ToQuat covers every branch") {
  // Rotations by pi about x, y and z give trace -1 and take the three non-trace branches.
  M3 rx, ry, rz;
  rx.m[1][1] = -1; rx.m[2][2] = -1;
  ry.m[0][0] = -1; ry.m[2][2] = -1;
  rz.m[0][0] = -1; rz.m[1][1] = -1;
  Quat qx = ToQuat(rx), qy = ToQuat(ry), qz = ToQuat(rz);
  CHECK(std::fabs(qx.x) == doctest::Approx(1));
  CHECK(std::fabs(qy.y) == doctest::Approx(1));
  CHECK(std::fabs(qz.z) == doctest::Approx(1));
  Quat qi = ToQuat(M3());
  CHECK(qi.w == doctest::Approx(1));
}

TEST_CASE("MaxEigVec4") {
  // Q diag(1, 5, 2, -3) Q^T with Q a rotation in the (0, 1) and (2, 3) planes: the top eigenvector is Q's column 1.
  double c = std::cos(0.3), s = std::sin(0.3), c2 = std::cos(1.1), s2 = std::sin(1.1);
  double Q[4][4] = {{c, -s, 0, 0}, {s, c, 0, 0}, {0, 0, c2, -s2}, {0, 0, s2, c2}};
  double L[4] = {1, 5, 2, -3}, A[4][4] = {};
  for (int i = 0; i < 4; i++)
    for (int j = 0; j < 4; j++)
      for (int k = 0; k < 4; k++) A[i][j] += Q[i][k] * L[k] * Q[j][k];
  double v[4];
  MaxEigVec4(A, v);
  double d = 0;
  for (int i = 0; i < 4; i++) d += v[i] * Q[i][1];
  CHECK(std::fabs(std::fabs(d) - 1) < 1e-12);
}

TEST_CASE("MinEig") {
  double A[kMaxDof][kMaxDof] = {};
  A[0][0] = 4;
  A[1][1] = 3;
  A[2][2] = 5;
  A[0][1] = A[1][0] = 1;
  // eigenvalues of [[4, 1], [1, 3]]: 3.5 +- sqrt(1.25)
  CHECK(MinEig(A, 3) == doctest::Approx(3.5 - std::sqrt(1.25)));
  CHECK(MinEig(A, 1) == 4);
}

TEST_CASE("Solve") {
  double A[kMaxDof][kMaxDof] = {};
  double rows[3][3] = {{0, 2, 1}, {1, 1, 1}, {2, 1, 3}};
  for (int i = 0; i < 3; i++)
    for (int j = 0; j < 3; j++) A[i][j] = rows[i][j];
  double want[3] = {1, -2, 3}, b[3] = {}, x[3];
  for (int i = 0; i < 3; i++)
    for (int j = 0; j < 3; j++) b[i] += A[i][j] * want[j];
  REQUIRE(Solve(A, b, x, 3));
  for (int i = 0; i < 3; i++) CHECK(x[i] == doctest::Approx(want[i]));
  double S[kMaxDof][kMaxDof] = {};
  S[0][0] = 1;
  S[0][1] = 2;
  S[1][0] = 2;
  S[1][1] = 4;
  CHECK(!Solve(S, b, x, 2));
}

TEST_CASE("Inv3") {
  M3 a = Ry(0.4) * Tilt(0.1, -0.2);
  a.m[0][0] *= 2;
  M3 ai;
  REQUIRE(Inv3(a, ai));
  M3 id = a * ai;
  for (int i = 0; i < 3; i++)
    for (int j = 0; j < 3; j++) CHECK(id.m[i][j] == doctest::Approx(i == j ? 1 : 0).epsilon(1e-12));
  M3 z;
  z.m[2][2] = 0;
  CHECK(!Inv3(z, ai));
}

TEST_CASE("Median") {
  CHECK(Median({}) == 0);
  CHECK(Median({3}) == 3);
  CHECK(Median({5, 1, 3}) == 3);
  CHECK(Median({4, 1, 3, 2}) == 2.5);
}
