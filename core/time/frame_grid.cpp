#include "core/time/frame_grid.h"

#include <algorithm>
#include <cmath>
#include <limits>

#include "core/math/linalg.h"

namespace lhsync {

namespace {

double PyMod(double a, double m) {
  double r = std::fmod(a, m);
  return r < 0 ? r + m : r;
}

// Widest empty stretch of the times h folded at P; *grid: the phase that ends it.
double FoldGap(const std::deque<double> &h, double P, double *grid) {
  std::vector<double> ph;
  ph.reserve(h.size());
  for (double v : h) ph.push_back(PyMod(v, P));
  std::sort(ph.begin(), ph.end());
  size_t n = ph.size(), best = 0;
  double bg = -1;
  for (size_t i = 0; i < n; i++) {
    double g = (i + 1 < n ? ph[i + 1] : ph[0] + P) - ph[i];
    if (g > bg) {
      bg = g;
      best = i;
    }
  }
  if (grid) *grid = ph[(best + 1) % n];
  return bg;
}

}  // namespace

double FrameGrid::FoldSpread(const std::deque<double> &h, double P) {
  std::vector<double> ph;
  ph.reserve(h.size() * 2);
  for (double v : h) ph.push_back(PyMod(v, P));
  std::sort(ph.begin(), ph.end());
  size_t n = ph.size(), m = (n * 9 + 9) / 10;
  for (size_t i = 0; i < n; i++) ph.push_back(ph[i] + P);
  double w = P;
  for (size_t i = 0; i < n; i++) w = std::min(w, ph[i + m - 1] - ph[i]);
  return w;
}

double FrameGrid::Learn(const std::deque<double> &h, double prev) {
  std::vector<double> d;
  for (size_t i = 1; i < h.size(); i++)
    if (h[i] - h[i - 1] > 0.005 && h[i] - h[i - 1] < 0.5) d.push_back(h[i] - h[i - 1]);
  if (d.size() < 20) return 0;
  double p0 = Median(d), span = h.back() - h.front();
  if (span < 20 * p0) return 0;
  // Steps of the period move the far end of the window by 2 ms (coarse), then by 0.05 ms (fine).
  double best = p0, bw = std::numeric_limits<double>::infinity(), coarse = 0.002 * p0 / span,
         fine = 0.00005 * p0 / span;
  auto check = [&](double p) {
    double w = FoldSpread(h, p);
    if (w < bw) {
      bw = w;
      best = p;
    }
  };
  double lo = prev > 0 ? 0.995 * prev : 0.9 * p0, hi = prev > 0 ? 1.005 * prev : 1.1 * p0;
  for (double p = lo; p <= hi; p += coarse) check(p);
  double c = best;
  for (double p = c - coarse; p <= c + coarse; p += fine) check(p);
  return bw <= 0.5 * best ? best : 0;
}

double FrameGrid::period(int cam) const {
  auto it = c_.find(cam);
  return it == c_.end() ? 0 : it->second.p;
}

bool FrameGrid::Lag(int cam, double t, double &lag) {
  auto &c = c_[cam];
  auto &h = c.h;
  h.push_back(t);
  while (!h.empty() && h.front() < t - kWindow) h.pop_front();
  auto &lh = c.longer;
  lh.push_back(t);
  while (!lh.empty() && lh.front() < t - kLearnWindow) lh.pop_front();
  if (h.size() < 40) return false;
  bool listed = !periods_.empty();
  if (listed && !c.p && !c.learn) {
    double best = periods_[0], spread = FoldSpread(h, best);
    for (size_t i = 1; i < periods_.size(); i++) {
      double s = FoldSpread(h, periods_[i]);
      if (s < spread) {
        spread = s;
        best = periods_[i];
      }
    }
    if (spread <= 0.5 * best) c.p = best;
    else c.learn = true;
  }
  if (!listed || c.learn) {
    if (t >= c.next && h.back() - h.front() >= 0.9 * kWindow) {
      double p = Learn(lh, c.p);
      if (p > 0) c.p = p;
      else if (c.p > 0 && FoldSpread(h, c.p) > 0.5 * c.p) {
        double q = Learn(h, 0);
        if (q > 0 && std::fabs(q - c.p) > 0.005 * c.p) {
          c.p = q;
          lh = h;
        }
      }
      c.next = t + kWindow;
    }
  }
  double P = c.p;
  if (P <= 0) return false;
  double grid;
  FoldGap(h, P, &grid);
  double l = PyMod(t - grid, P);
  lag = l > P - std::min(0.01, P / 8) ? l - P : l;
  return true;
}

}  // namespace lhsync
