#include "core/math/linalg.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <utility>

namespace lhsync {

void MaxEigVec4(const double A[4][4], double v[4]) {
  double a[4][4], V[4][4] = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}};
  memcpy(a, A, sizeof a);
  for (int sweep = 0; sweep < 50; sweep++) {
    double off = 0;
    for (int i = 0; i < 4; i++)
      for (int j = i + 1; j < 4; j++) off += a[i][j] * a[i][j];
    if (off < 1e-30) break;
    for (int p = 0; p < 4; p++)
      for (int q = p + 1; q < 4; q++) {
        if (std::fabs(a[p][q]) < 1e-300) continue;
        double th = (a[q][q] - a[p][p]) / (2 * a[p][q]);
        double t = (th >= 0 ? 1 : -1) / (std::fabs(th) + std::sqrt(th * th + 1));
        double c = 1 / std::sqrt(t * t + 1), s = t * c;
        for (int k = 0; k < 4; k++) {
          double akp = a[k][p], akq = a[k][q];
          a[k][p] = c * akp - s * akq;
          a[k][q] = s * akp + c * akq;
          double vkp = V[k][p], vkq = V[k][q];
          V[k][p] = c * vkp - s * vkq;
          V[k][q] = s * vkp + c * vkq;
        }
        for (int k = 0; k < 4; k++) {
          double apk = a[p][k], aqk = a[q][k];
          a[p][k] = c * apk - s * aqk;
          a[q][k] = s * apk + c * aqk;
        }
      }
  }
  int b = 0;
  for (int i = 1; i < 4; i++)
    if (a[i][i] > a[b][b]) b = i;
  for (int k = 0; k < 4; k++) v[k] = V[k][b];
}

double MinEig(const double A[kMaxDof][kMaxDof], int n) {
  double a[kMaxDof][kMaxDof];
  memcpy(a, A, sizeof a);
  for (int sweep = 0; sweep < 50; sweep++) {
    double off = 0;
    for (int i = 0; i < n; i++)
      for (int j = i + 1; j < n; j++) off += a[i][j] * a[i][j];
    if (off < 1e-30) break;
    for (int p = 0; p < n; p++)
      for (int q = p + 1; q < n; q++) {
        if (std::fabs(a[p][q]) < 1e-300) continue;
        double th = (a[q][q] - a[p][p]) / (2 * a[p][q]);
        double t = (th >= 0 ? 1 : -1) / (std::fabs(th) + std::sqrt(th * th + 1));
        double c = 1 / std::sqrt(t * t + 1), s = t * c;
        for (int k = 0; k < n; k++) {
          double akp = a[k][p], akq = a[k][q];
          a[k][p] = c * akp - s * akq;
          a[k][q] = s * akp + c * akq;
        }
        for (int k = 0; k < n; k++) {
          double apk = a[p][k], aqk = a[q][k];
          a[p][k] = c * apk - s * aqk;
          a[q][k] = s * apk + c * aqk;
        }
      }
  }
  double m = a[0][0];
  for (int i = 1; i < n; i++) m = std::min(m, a[i][i]);
  return m;
}

bool Solve(const double A[kMaxDof][kMaxDof], const double *b, double *x, int n) {
  double M[kMaxDof][kMaxDof + 1];
  for (int i = 0; i < n; i++) {
    for (int j = 0; j < n; j++) M[i][j] = A[i][j];
    M[i][n] = b[i];
  }
  for (int c = 0; c < n; c++) {
    int p = c;
    for (int r = c + 1; r < n; r++)
      if (std::fabs(M[r][c]) > std::fabs(M[p][c])) p = r;
    if (std::fabs(M[p][c]) < 1e-300) return false;
    if (p != c)
      for (int j = 0; j <= n; j++) std::swap(M[p][j], M[c][j]);
    for (int r = 0; r < n; r++) {
      if (r == c) continue;
      double f = M[r][c] / M[c][c];
      for (int j = c; j <= n; j++) M[r][j] -= f * M[c][j];
    }
  }
  for (int i = 0; i < n; i++) x[i] = M[i][n] / M[i][i];
  return true;
}

bool Inv3(const M3 &a, M3 &o) {
  const double(*m)[3] = a.m;
  double c00 = m[1][1] * m[2][2] - m[1][2] * m[2][1], c01 = m[1][2] * m[2][0] - m[1][0] * m[2][2],
         c02 = m[1][0] * m[2][1] - m[1][1] * m[2][0];
  double det = m[0][0] * c00 + m[0][1] * c01 + m[0][2] * c02;
  if (!(std::fabs(det) > 1e-300)) return false;
  double k = 1 / det;
  o.m[0][0] = c00 * k; o.m[1][0] = c01 * k; o.m[2][0] = c02 * k;
  o.m[0][1] = (m[0][2] * m[2][1] - m[0][1] * m[2][2]) * k;
  o.m[1][1] = (m[0][0] * m[2][2] - m[0][2] * m[2][0]) * k;
  o.m[2][1] = (m[0][1] * m[2][0] - m[0][0] * m[2][1]) * k;
  o.m[0][2] = (m[0][1] * m[1][2] - m[0][2] * m[1][1]) * k;
  o.m[1][2] = (m[0][2] * m[1][0] - m[0][0] * m[1][2]) * k;
  o.m[2][2] = (m[0][0] * m[1][1] - m[0][1] * m[1][0]) * k;
  return true;
}

double Median(std::vector<double> v) {
  if (v.empty()) return 0;
  size_t n = v.size(), h = n / 2;
  std::nth_element(v.begin(), v.begin() + h, v.end());
  double hi = v[h];
  if (n & 1) return hi;
  double lo = *std::max_element(v.begin(), v.begin() + h);
  return (lo + hi) / 2;
}

}  // namespace lhsync
