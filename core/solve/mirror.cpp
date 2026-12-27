// The mirror check and the evidence of the lighthouse devices worn or held.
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

// The motion of the devices first: worn or held, they follow the head, and an alignment and its mirror (turned 180 deg)
// move them opposite ways.
int Solver::BodyFavours(const X4 &a, const X4 &b, double &da, double &db, std::string &how, double *ma_out,
                        double *mb_out) const {
  how.clear();
  da = body_ ? body_(a) : NAN;
  db = body_ ? body_(b) : NAN;
  double moved = 0, ma = motion_ ? motion_(a, moved) : NAN, mb = motion_ ? motion_(b, moved) : NAN;
  if (ma_out) *ma_out = ma;
  if (mb_out) *mb_out = mb;
  int by_motion = 0, by_place = 0;
  std::string how_motion, how_place;
  if (std::isfinite(ma) && std::isfinite(mb) && moved >= kBodyMoved && std::max(ma, mb) >= kBodyCorr &&
      std::fabs(ma - mb) >= 2 * kBodyCorr) {
    by_motion = ma > mb ? 1 : 2;
    how_motion = "motion";
  }
  if (std::isfinite(da) && std::isfinite(db) && std::min(da, db) < kBodyNear && std::fabs(da - db) > kBodyGap) {
    by_place = da < db ? 1 : 2;
    how_place = "place";
  }
  // Motion and distance favour opposite alignments: neither counts, the current fit stays.
  if (by_motion && by_place && by_motion != by_place) {
    how = "disagree";
    return 0;
  }
  how = by_motion ? how_motion : how_place;
  return by_motion ? by_motion : by_place;
}

// Worn devices move with the head, so their motion gives the alignment's yaw without a sighting. true: x is over 45 deg
// off that yaw.
bool Solver::MotionDenies(const X4 &x) const {
  if (!motion_) return false;
  double moved = 0;
  X4 side = x;
  side[0] += kPi / 2;
  const double along = motion_(x, moved), across = motion_(side, moved);  // cosine and sine parts of the correlation
  const double best = std::hypot(along, across);
  return moved >= kMotionMoved && best >= kMotionCorr && along < best * std::sqrt(0.5);
}

// Stations facing each other, in a square or in an equal-sided triangle fit one another's places almost as well when the
// alignment is turned, which puts every lighthouse device across the room. Tries each pair of stations as far apart as
// the two best-seen ones in the places of those two. With a current fit only the mirror (the two swapped) is tried.
void Solver::CheckMirror(X4 &best, int &bs, const std::vector<V3> &S, const std::vector<V3> &Z, const Rays &r,
                         const Rays &t, double now) {
  acq_forced_ = false;
  acq_wait_ = false;
  std::vector<int> c;
  Support(best, S, Z, t, INLIER, c);
  size_t a = 0, b = 1;  // the two best-seen stations
  if (c[b] > c[a]) std::swap(a, b);
  for (size_t k = 2; k < c.size(); k++) {
    if (c[k] > c[a]) { b = a; a = k; }
    else if (c[k] > c[b]) b = k;
  }
  struct Tied { X4 x; int support; };
  std::vector<Tied> tied{{best, bs}};
  std::vector<V3> P, Zq;
  Predict(best, S, Z, P, Zq);
  const V3 ab = S[a] - S[b];
  for (size_t i = 0; i < S.size(); i++)
    for (size_t j = 0; j < S.size(); j++) {
      const bool swap = i == b && j == a;
      if (i == j || (i == a && j == b) || (has_x_ && !swap)) continue;
      const V3 ij = S[i] - S[j];
      if (!swap && (std::fabs(std::hypot(ij.x, ij.z) - std::hypot(ab.x, ab.z)) > kTurnMiss ||
                    std::fabs(ij.y - ab.y) > kTurnMiss))
        continue;
      // The stations' spacing and heights differ from what the cameras see: the refit starts with a wide gate.
      X4 m = swap ? Mirror(best, S[a], S[b]) : YawFit({S[i], S[j]}, {P[a], P[b]});
      for (double gate : {2.0, 1.0, 0.6}) {
        FitR f = Fit(m, S, Z, r, now, gate, nullptr);
        if (!f.ok) break;
        m = f.x;
      }
      if (std::any_of(tied.begin(), tied.end(), [&](const Tied &o) { return Apart(m, o.x, S) < kMirrorSame; })) continue;
      std::vector<int> cm;
      Support(m, S, Z, t, INLIER, cm);
      tied.push_back({m, Score(cm)});
    }
  if (!has_x_) {
    const size_t all = tied.size();
    std::vector<Tied> kept;
    for (const Tied &o : tied)
      if (!MotionDenies(o.x)) kept.push_back(o);
    if (kept.empty()) {
      if (tie_since_ < 0) tie_since_ = now;
      acq_wait_ = now - tie_since_ < kMirrorWait;
      if (acq_wait_) {
        if (amb_state_ != 8) emit_("align.motion_denied", {FNum("yaw_deg", best[0] * kDeg, 1), FInt("support", bs), FInt("fits", (int)all)});
        amb_state_ = 8;
        return;
      }
    } else if (kept.size() < all) {
      tied = kept;
      best = tied[0].x;
      bs = tied[0].support;
    }
  }
  if (tied.size() == 1) { tie_since_ = -1; return; }  // every turn converged to the best fit, or motion denies it
  auto top = std::max_element(tied.begin(), tied.end(), [](const Tied &u, const Tied &v) { return u.support < v.support; });
  // Under ACQ / 2 no fit can be taken (Step): no tie.
  if (top->support < ACQ / 2) { amb_state_ = 0; tie_since_ = -1; return; }
  if (top->support > 2 * bs) std::swap(tied[0], *top);
  best = tied[0].x;
  bs = tied[0].support;
  // Within a factor 2 of thinned support they are a tie.
  tied.erase(std::remove_if(tied.begin() + 1, tied.end(), [&](const Tied &o) { return o.support * 2 < bs; }), tied.end());
  if (tied.size() == 1) { amb_state_ = 0; tie_since_ = -1; return; }
  double db, dm, mcb = NAN, mcm = NAN;
  std::string how;
  size_t pick = 0;
  for (size_t i = 1; i < tied.size(); i++)
    if (BodyFavours(tied[pick].x, tied[i].x, db, dm, how) == 2) pick = i;
  std::vector<size_t> left{pick};  // pick and the fits the devices cannot tell from it
  for (size_t i = 0; i < tied.size(); i++)
    if (i != pick && BodyFavours(tied[pick].x, tied[i].x, db, dm, how) != 1) left.push_back(i);
  int state;
  const char *outcome;
  bool rotor = false;
  if (left.size() == 1) {
    state = pick ? 1 : 2;
    outcome = pick ? "mirror" : "fit";
  } else if (has_x_) {
    for (size_t i : left)
      if (Apart(tied[i].x, x_, S) < Apart(tied[pick].x, x_, S)) pick = i;
    state = 3;
    outcome = "current";
  } else {
    state = 4;
    outcome = "undecided";
    std::vector<std::string> keys;
    std::vector<V3> S2, Z2;
    Stations(keys, S2, Z2);
    int own = 0;  // stations with a channel of their own
    {
      std::lock_guard<std::mutex> g(m_);
      std::vector<int> ch;
      for (const std::string &k : keys) {
        auto it = ch_.find(k);
        if (it != ch_.end() && it->second > 0) ch.push_back(it->second);
      }
      for (int v : ch) own += std::count(ch.begin(), ch.end(), v) == 1;
    }
    if (own >= 2) {  // the fit whose sightings gain least from renaming the stations, by kSwapGain
      RotorCtx ctx;
      rotor = RotorContext(keys, ctx);
      double least = kInf, next = kInf;
      size_t named = pick;
      for (size_t i : left) {
        RotorId id;
        rotor = rotor && RotorNaming(ctx, tied[i].x, keys.size(), S, Z, id);
        if (!rotor) break;
        if (id.gain < least) { next = least; least = id.gain; named = i; }
        else next = std::min(next, id.gain);
      }
      rotor = rotor && next - least > kSwapGain;
      if (rotor) {
        pick = named;
        state = pick ? 5 : 6;
        outcome = pick ? "mirror" : "fit";
      }
    }
    // More sightings or device motion can still decide it.
    if (!rotor && (own >= 2 || std::isfinite(db))) {
      if (tie_since_ < 0) tie_since_ = now;
      if (now - tie_since_ < kMirrorWait) {
        state = 7;
        outcome = "wait";
        acq_wait_ = true;
      }
    }
  }
  if (!acq_wait_) tie_since_ = -1;
  if (state != amb_state_) {
    const Tied &other = tied[pick ? pick : 1];
    BodyFavours(best, other.x, db, dm, how, &mcb, &mcm);
    std::vector<Field> f{FNum("yaw_deg", best[0] * kDeg, 1), FInt("support", bs), FNum("mirror_yaw_deg", other.x[0] * kDeg, 1),
                         FInt("mirror_support", other.support), FInt("fits", (int)tied.size()), FStr("outcome", outcome)};
    AddBody(f, rotor ? "rotor" : how, db, dm, mcb, mcm);
    emit_("mirror.tie", f);
  }
  amb_state_ = state;
  best = tied[pick].x;
  bs = tied[pick].support;
  // acq_forced_: the devices' evidence turns the current fit into its own mirror.
  acq_forced_ = (state == 1 || state == 2) && has_x_ && Apart(best, x_, S) > kMirrorSame &&
                Apart(tied[pick ? 0 : 1].x, x_, S) < kFar;
}

}  // namespace lhsync
