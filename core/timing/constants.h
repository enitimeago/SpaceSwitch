// Thresholds of the pose delay estimate (core/timing/pose_timing.h).
#pragma once

namespace lhsync {

constexpr double kNearDeg = 5.0;  // deg, a fast-head sighting counts when it lies this close to a station
constexpr int kTimingFirstN = 200;  // such sightings for the first estimate (wide search)
constexpr int kTimingNextN = 40;    // such sightings for a later estimate (narrow search)
constexpr int kTimingFullN = 270;   // sightings per turn direction (times 2) at which a later estimate is taken whole
// deg/s, yaw rate above which a sighting counts as a left or right turn; s, largest difference of the left-turn and
// right-turn estimates.
constexpr double kTimingTurn = 10.0, kTimingSplit = 0.030;
// Resamples of the estimate, and the largest 5..95 % spread of their means (s).
constexpr int kTimingBoot = 200;
constexpr double kTimingCI = 0.006;

}  // namespace lhsync
