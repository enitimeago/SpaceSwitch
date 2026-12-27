// Thresholds of the frame grid (core/time/frame_grid.h).
#pragma once
#include <cstddef>

namespace lhsync {

constexpr double kGridWindow = 10.0;       // s of detection times the frame grid folds.
constexpr double kGridLearnWindow = 30.0;  // s of detection times a learned frame period is fitted to.

// Clock mapping (core/time/clock_sync.h): per kClockBin of headset time the round trip with the shortest time is kept;
// the newest kClockBins bins give the line, a line needs kClockLineBins.
constexpr double kClockBin = 10.0;   // s
constexpr size_t kClockBins = 30;    // bins
constexpr size_t kClockLineBins = 3;  // bins
constexpr double kRttMax = 1.0;      // s. Round trips longer than this are not used.
// With kRttGateBins or more kept bins, the line leaves out the bins whose round trip exceeds kRttGate times the median
// round trip of the kept bins (arrival bins have round trip 0: no gate).
constexpr size_t kRttGateBins = 6;   // bins
constexpr double kRttGate = 1.5;     // times the median round trip.

}  // namespace lhsync
