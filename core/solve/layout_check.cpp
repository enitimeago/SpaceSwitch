// The layout check: stations the cameras see off the station source's places (three or more stations).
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

// The station source's places against the cameras, three or more stations (two-station rooms: EngineCore::PlaceStep).
void Solver::CheckLayout(const std::vector<std::string> &keys, const std::vector<V3> &S, const std::vector<V3> &Z) {
  using namespace layout_check;
  double P = frame_p_;
  if (!has_x_ || !(P > 0) || keys.size() < 3 || !in_image_) return;
  std::vector<double> tau(keys.size(), 0.0);
  {
    std::lock_guard<std::mutex> g(m_);
    for (size_t k = 0; k < keys.size(); k++) {
      auto it = ch_.find(keys[k]);
      if (it != ch_.end()) tau[k] = RotorPeriod(it->second);
    }
  }
  std::vector<size_t> u;  // the stations with a channel of their own
  std::vector<double> tu;
  for (size_t k = 0; k < keys.size(); k++)
    if (tau[k] && std::count(tau.begin(), tau.end(), tau[k]) == 1) { u.push_back(k); tu.push_back(tau[k]); }
  if (u.size() < 3) return;
  Rays r = Bright(GetRays(since_));
  std::vector<CamFrame> fr;
  {
    std::lock_guard<std::mutex> g(m_);
    for (auto &f : frames_)
      if (f.t >= since_) fr.push_back(f);
  }
  std::vector<V3> Pq, Zq;
  Predict(x_, S, Z, Pq, Zq);
  std::vector<int> at(r.size(), -1);  // the station whose place a sighting is within kNear deg of; -2: none within GATE
  for (size_t n = 0; n < r.size(); n++) {
    if (!std::isfinite(r.G[n])) continue;
    int k;
    double a;
    Nearest(Pq, Zq, r.O[n], r.D[n], k, a);
    if (a < kNear) at[n] = k;
    else if (!(a < GATE)) at[n] = -2;
  }
  // The short frames a place was in view of (facing z, when given), and which of them saw it.
  auto view = [&](V3 q, const V3 *z, const std::set<std::pair<int, double>> &saw) {
    std::vector<InView> v;
    for (auto &f : fr) {
      V3 U = q - f.o;
      double d = norm(U);
      if ((z && !(dot(U, *z) >= 0.2 * d)) || !in_image_(f.cam, T(f.R) * (U * (1 / d)))) continue;
      v.push_back({f.cam, f.g, saw.count({f.cam, f.g}) > 0});
    }
    std::sort(v.begin(), v.end(), [](const InView &a, const InView &b) { return a.cam != b.cam ? a.cam < b.cam : a.g < b.g; });
    return v;
  };
  auto named = [&](const std::vector<double> &sc) {  // the rotor (of u) followed by kNamed over the others, or -1
    int b = (int)(std::max_element(sc.begin(), sc.end()) - sc.begin());
    double other = 0;
    for (size_t i = 0; i < sc.size(); i++)
      if ((int)i != b) other = std::max(other, sc[i]);
    return sc[b] - other >= kNamed ? b : -1;
  };
  std::vector<std::set<std::pair<int, double>>> saw(keys.size());
  for (size_t n = 0; n < r.size(); n++)
    if (at[n] >= 0) saw[at[n]].insert({r.C[n], r.G[n]});
  std::vector<size_t> ok, gone;  // of u: seen at their places and following their rotors; in view there and unseen
  for (size_t i = 0; i < u.size(); i++) {
    std::vector<InView> v = view(Pq[u[i]], &Zq[u[i]], saw[u[i]]);
    int seen = 0;
    for (auto &e : v) seen += e.seen;
    std::vector<double> sc;
    if ((int)v.size() >= kView && seen * 50 <= (int)v.size()) gone.push_back(i);
    else if (SeenScores(v, tu, P, sc) && named(sc) == (int)i) ok.push_back(i);
  }
  if (ok.size() < 2 || gone.empty()) return;
  std::vector<size_t> fn, vn;  // sightings no place explains; one per (head, direction) cell votes
  {
    std::unordered_map<CellKey, int, CellHash> cells;
    for (size_t n = 0; n < r.size(); n++)
      if (at[n] == -2) {
        fn.push_back(n);
        if (cells.emplace(KeyOf(r.O[n], r.D[n]), 0).second) vn.push_back(n);
      }
  }
  if ((int)fn.size() < kLight) return;
  auto off = [&](V3 q, size_t n) {  // deg
    V3 w = q - r.O[n];
    double d = norm(w);
    return d > 0.4 ? std::acos(std::max(-1.0, std::min(1.0, dot(w, r.D[n]) / d))) * kDeg : kInf;
  };
  const int64_t kO = 1 << 20;  // cells: 21 bits per coordinate
  std::vector<char> left(r.size(), 0);
  for (size_t n : fn) left[n] = 1;
  for (int it = 0; it < 6; it++) {
    std::unordered_map<int64_t, int> vote;
    for (size_t n : vn) {
      if (!left[n]) continue;
      int64_t last = -1;
      for (double d = 0.6; d < 7.0; d += kVox / 2) {
        V3 p = r.O[n] + r.D[n] * d;
        int64_t c = ((int64_t)std::floor(p.x / kVox) + kO) << 42 | ((int64_t)std::floor(p.y / kVox) + kO) << 21 |
                    ((int64_t)std::floor(p.z / kVox) + kO);
        if (c != last) vote[c]++;
        last = c;
      }
    }
    int64_t best = -1;
    int bv = 0;
    for (auto &kv : vote)
      if (kv.second > bv || (kv.second == bv && kv.first < best)) { best = kv.first; bv = kv.second; }
    if (bv < 10) break;
    V3 q{((best >> 42) - kO + 0.5) * kVox, (((best >> 21) & 0x1FFFFF) - kO + 0.5) * kVox, ((best & 0x1FFFFF) - kO + 0.5) * kVox};
    std::vector<size_t> near;
    for (int rep = 0; rep < 6; rep++) {
      near.clear();
      for (size_t n : fn)
        if (left[n] && off(q, n) < (rep < 3 ? 2.0 : 0.7)) near.push_back(n);
      if (near.size() < 10) break;
      M3 A;
      A.m[0][0] = A.m[1][1] = A.m[2][2] = 0;
      double bq[3] = {0, 0, 0};
      for (size_t n : near) {
        double dv[3] = {r.D[n].x, r.D[n].y, r.D[n].z}, ov[3] = {r.O[n].x, r.O[n].y, r.O[n].z};
        for (int i = 0; i < 3; i++)
          for (int j = 0; j < 3; j++) {
            double pij = (i == j ? 1 : 0) - dv[i] * dv[j];
            A.m[i][j] += pij;
            bq[i] += pij * ov[j];
          }
      }
      M3 Ai;
      if (!Inv3(A, Ai)) { near.clear(); break; }
      q = Ai * V3{bq[0], bq[1], bq[2]};
    }
    for (size_t n : fn)
      if (left[n] && off(q, n) < 2.0) left[n] = 0;
    if ((int)near.size() < kLight) continue;
    // Seen from directions kPar apart or more: its depth is known.
    V3 m{};
    std::vector<V3> w;
    for (size_t n : near) {
      V3 e = r.O[n] - q;
      w.push_back(e * (1 / norm(e)));
      m += w.back();
    }
    m = m * (1 / norm(m));
    std::vector<double> pa;
    for (auto &e : w) pa.push_back(std::acos(std::max(-1.0, std::min(1.0, dot(e, m)))) * kDeg);
    std::sort(pa.begin(), pa.end());
    double par = pa[pa.size() * 9 / 10];
    std::set<std::pair<int, double>> sq;
    for (size_t n : fn)
      if (off(q, n) < kNear) sq.insert({r.C[n], r.G[n]});
    std::vector<double> sc;
    bool scored = SeenScores(view(q, nullptr, sq), tu, P, sc);
    int i = scored ? named(sc) : -1;
    if (i < 0 || par < kPar || std::find(gone.begin(), gone.end(), (size_t)i) == gone.end()) continue;
    size_t k = u[i];
    double worst = 0, moved = norm(q - Pq[k]);
    std::string js, ds, dc;
    for (size_t j = 0; j < ok.size(); j++) {
      size_t kj = u[ok[j]];
      double a = norm(S[k] - S[kj]), b = norm(q - Pq[kj]);
      worst = std::max(worst, std::fabs(b - a));
      const char *sep = j == 0 ? "" : ",";
      js += sep + keys[kj];
      ds += sep + Fmt("%.2f", a);
      dc += sep + Fmt("%.2f", b);
    }
    if (worst < kMoved) continue;
    auto said = layout_said_.find(keys[k]);
    if (said != layout_said_.end() && std::fabs(said->second - moved) < kMoved) continue;
    layout_said_[keys[k]] = moved;
    emit_("layout.off", {FStr("station", keys[k]), FStr("others", js), FStr("runtime_distances_m", ds),
                         FStr("camera_distances_m", dc), FNum("off_m", moved, 2)});
  }
}

}  // namespace lhsync
