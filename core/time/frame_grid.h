// Frame grid of each camera: the times of its short frames on the headset clock, from their detection times.
#pragma once
#include <deque>
#include <map>
#include <utility>
#include <vector>

#include "core/time/constants.h"

namespace lhsync {

class FrameGrid {
 public:
  static constexpr double kWindow = kGridWindow;
  static constexpr double kLearnWindow = kGridLearnWindow;

  // periods: the short-frame periods the camera can have (s).
  explicit FrameGrid(std::vector<double> periods = {}) : periods_(std::move(periods)) {}

  // t: detection time of a short frame of camera cam (s, headset clock), in rising order per camera.
  bool Lag(int cam, double t, double &lag);
  // s, the short-frame period of camera cam; 0 while unknown.
  double period(int cam) const;

  // Width of the narrowest phase band (s) that holds 90 % of the times h folded at period P.
  static double FoldSpread(const std::deque<double> &h, double P);
  // The period (s) the detection times h fold at most tightly near their median gap (within 10 %), or within 0.5 % of
  // prev when prev > 0.
  static double Learn(const std::deque<double> &h, double prev);

 private:
  struct Cam {
    std::deque<double> h, longer;
    double p = 0, next = 0;
    bool learn = false;
  };
  std::vector<double> periods_;
  std::map<int, Cam> c_;
};

}  // namespace lhsync
