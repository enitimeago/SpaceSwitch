// Thresholds of the head pose history (core/track/pose_history.h).
#pragma once

namespace lhsync {

constexpr int kPosesKept = 1 << 17;  // head poses in the ring.
constexpr double kBreakSettle = 0.2;   // s. A jump of the pose stream is decided this long after it.
constexpr double kBreakSpan = 0.12;    // s. Head motion is measured this long before and after a jump.
constexpr double kBreakSlack = 0.05;   // s. A pose back near one of this long before a jump makes it a glitch.
constexpr double kBreakStall = 0.05;   // s. A gap between poses longer than this before a jump is a stall.
constexpr double kBreakBefore = 0.15;  // s. Stalls are looked for this long before a jump.

}  // namespace lhsync
