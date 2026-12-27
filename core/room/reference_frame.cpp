#include "core/room/reference_frame.h"

#include <algorithm>
#include <cmath>

#include "core/math/linalg.h"
#include "core/math/quat.h"

namespace lhsync {

double FitTurn(const std::vector<V3> &a, const std::vector<V3> &b, const std::vector<char> &use, const M3 &prev, M3 &R,
               V3 &ca, V3 &cb) {
  std::vector<size_t> u;
  for (size_t i = 0; i < a.size(); i++)
    if (use[i]) u.push_back(i);
  ca = cb = {};
  for (size_t i : u) {
    ca += a[i];
    cb += b[i];
  }
  ca = ca * (1.0 / u.size());
  cb = cb * (1.0 / u.size());
  double line = 0;  // m, largest distance of a point from the line through the two farthest apart
  if (u.size() >= 3) {
    size_t i0 = u[0], i1 = u[1];
    for (size_t i : u)
      for (size_t j : u)
        if (norm(a[i] - a[j]) > norm(a[i0] - a[i1])) {
          i0 = i;
          i1 = j;
        }
    V3 d = a[i1] - a[i0];
    d = d * (1.0 / norm(d));
    for (size_t i : u) line = std::max(line, norm(cross(a[i] - a[i0], d)));
  }
  if (line >= kLine) {
    double S[3][3] = {};
    for (size_t i : u) {
      V3 p = a[i] - ca, q = b[i] - cb;
      for (int r = 0; r < 3; r++)
        for (int c = 0; c < 3; c++) S[r][c] += p[r] * q[c];
    }
    double N[4][4] = {
        {S[0][0] + S[1][1] + S[2][2], S[1][2] - S[2][1], S[2][0] - S[0][2], S[0][1] - S[1][0]},
        {S[1][2] - S[2][1], S[0][0] - S[1][1] - S[2][2], S[0][1] + S[1][0], S[2][0] + S[0][2]},
        {S[2][0] - S[0][2], S[0][1] + S[1][0], -S[0][0] + S[1][1] - S[2][2], S[1][2] + S[2][1]},
        {S[0][1] - S[1][0], S[2][0] + S[0][2], S[1][2] + S[2][1], -S[0][0] - S[1][1] + S[2][2]}};
    double v[4];
    MaxEigVec4(N, v);
    R = ToM3(Quat{v[0], v[1], v[2], v[3]});
  } else {
    const auto &m = prev.m;
    M3 tilt = Ry(-std::atan2(m[0][2] - m[2][0], m[0][0] + m[2][2])) * prev;
    double sn = 0, cs = 0;
    for (size_t i : u) {
      V3 p = tilt * (a[i] - ca), q = b[i] - cb;
      sn += p.z * q.x - p.x * q.z;
      cs += p.x * q.x + p.z * q.z;
    }
    R = u.size() >= 2 ? Ry(std::atan2(sn, cs)) * tilt : prev;
  }
  double worst = 0;
  for (size_t i : u) worst = std::max(worst, norm(R * (a[i] - ca) - (b[i] - cb)));
  return worst;
}

bool ReferenceFrame::Layout(const StationMap &raw, M3 &Cs, V3 &o, std::string &left, double &off,
                            double &miss) const {
  std::vector<std::string> keys;
  std::vector<V3> a, b;
  M3 prev = Cs_;
  for (auto &kv : raw) {
    auto r = f_.ref.find(kv.first);
    if (r == f_.ref.end()) continue;
    if (keys.empty() && ok_ != 1) prev = r->second.second * T(kv.second.second);  // first station's turn
    keys.push_back(kv.first);
    a.push_back(kv.second.first);
    b.push_back(r->second.first);
  }
  if (keys.empty()) return false;
  std::vector<char> use(keys.size(), 1);
  V3 ca, cb;
  double worst = FitTurn(a, b, use, prev, Cs, ca, cb);
  left.clear();
  off = 0;
  double moved = room_ ? kRoomMoved : kMoved;
  if (keys.size() >= 3 && worst > moved) {
    double best = moved;
    M3 R;
    V3 pa, pb;
    for (size_t i = 0; i < keys.size(); i++) {
      use.assign(keys.size(), 1);
      use[i] = 0;
      double w = FitTurn(a, b, use, prev, R, pa, pb);
      if (w < best) {
        best = w;
        left = keys[i];
        off = norm(R * (a[i] - pa) - (b[i] - pb));
        Cs = R;
        ca = pa;
        cb = pb;
      }
    }
    if (!left.empty()) worst = best;
  }
  miss = worst;
  o = ca + T(Cs) * (f_.anchor_p - cb);  // raw point that maps to the anchor's ref place
  return true;
}

void ReferenceFrame::Update(const StationMap &raw) {
  if (!f_.loaded) return;
  M3 Cs;
  V3 o;
  bool lay = layout();
  if (lay && room_ && ok_ == 1 && !refit_) {
    Cs = Cs_;
    o = o_;
  } else if (lay) {
    std::string left;
    double off;
    if (!Layout(raw, Cs, o, left, off, miss_)) return;
    if (left != left_ && !left.empty() && !room_ && listener_) {
      Change c;
      c.kind = Change::kLeftOut;
      c.station = left;
      c.off_m = off;
      listener_(c);
    }
    left_ = left;
    refit_ = false;
  } else {
    auto it = raw.find(f_.anchor);
    if (it == raw.end()) return;
    Cs = f_.anchor_R * T(it->second.second);
    o = it->second.first;
  }
  double ang = RotDeg(Cs);
  int ok = lay || ang < kMaxRot;
  if ((ok != ok_ || (ok && RotDeg(Cs * T(Cs_)) > 0.01)) && listener_) {
    Change c;
    c.kind = Change::kTurned;
    c.deg = ang;
    c.ok = ok != 0;
    listener_(c);
  }
  ok_ = ok;
  if (ok) {
    Cs_ = Cs;
    GC_ = grav_ ? G_ : M3();
    C_ = (grav_ ? G_ : f_.level) * Cs;
    o_ = o;
    oref_ = f_.anchor_p;
  } else {
    Cs_ = C_ = GC_ = M3();
    o_ = {};
    oref_ = {};
  }
}

void ReferenceFrame::Reset() {
  Cs_ = C_ = GC_ = M3();
  o_ = oref_ = V3{};
  ok_ = -1;
  miss_ = 0;
  left_.clear();
}

}  // namespace lhsync
