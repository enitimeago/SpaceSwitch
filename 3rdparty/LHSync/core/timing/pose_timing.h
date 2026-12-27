// Pose delay: the time from a camera frame's grid point to the head pose that belongs to it, estimated from sightings
// taken while the head turns.
#pragma once
#include <deque>
#include <vector>

#include "core/math/vec.h"
#include "core/solve/solver.h"
#include "core/timing/constants.h"
#include "core/track/pose_history.h"

namespace lhsync {

class PoseTiming {
 public:
  // A sighting: grid time tg (s, PC clock), ray origin od and direction dd in headset-device coordinates, grid time hg
  // (s, headset clock), camera, peak >= kBright, solid angle sr (sr).
  struct Rec {
    double tg;
    V3 od, dd;
    double hg;
    int cam;
    bool bright;
    float sr;
  };
  // Keeps the sightings of the last 120 s, at most 20000.
  void Record(double tg, V3 od, V3 dd, double hg, int cam, bool bright, double sr);
  const std::deque<Rec> &recs() const { return rec_; }
  void DropBefore(double tg) {
    while (!rec_.empty() && rec_.front().tg < tg) rec_.pop_front();
  }
  // Estimates of the left-turn and right-turn sightings (s, NaN when none), their counts, and the 5..95 % spread of the
  // resampled mean (s, NaN when not computed).
  struct Split {
    double left, right;
    int nl = 0, nr = 0;
    double ci;
  };
  // Grid search of the pose delay best (s) on the fast-head sightings (15..150 deg/s) of the last 120 s against x
  // refitted on the slow ones (under 10 deg/s, head not still).
  bool Estimate(const PoseHistory &poses, const X4 &x, const std::vector<V3> &S, const std::vector<V3> &Z, double cur,
                bool wide, double &best, int &n, Split &sp, double lim);

 private:
  std::deque<Rec> rec_;
  bool Search(const PoseHistory &poses, const X4 &x, const std::vector<V3> &S, const std::vector<V3> &Z, double cur,
              bool wide, double &best, int &n, Split &sp, bool &edge, double lim);
};

// x refitted to the sightings (origins O, directions D, solid angles A.
bool RefitSlow(X4 &x, const std::vector<V3> &S, const std::vector<V3> &Z, const std::vector<V3> &O,
               const std::vector<V3> &D, const std::vector<float> &A, double lim);

}  // namespace lhsync
