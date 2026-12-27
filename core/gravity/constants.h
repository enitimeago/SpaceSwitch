// Constants of the gravity filter.
#pragma once
#include <cstddef>

#include "core/math/vec.h"

namespace lhsync {
namespace gravity {

constexpr double kKeepS = 20;          // 20 s: IMU samples and poses kept per device
constexpr double kPoseStep = 0.002;    // 0.002 s: least time between two kept poses
constexpr double kWin = 1.0;           // 1 s: window length
constexpr double kMaxImuGap = 0.03;    // 0.03 s: a larger gap between IMU samples drops the window
constexpr double kMaxPoseGap = 0.05;   // 0.05 s: a larger gap between poses drops the window
constexpr double kVelHalf = 0.03;      // 0.03 s: half width of the pose span of a velocity fit
constexpr double kLagSpan = 15;        // 15 s: span of the IMU clock fit against the poses
constexpr double kLagEvery = 30;       // 30 s: time between two clock fits once the clock is known
constexpr double kLagFirstEvery = 5;   // 5 s: time between two clock fits before the clock is known
constexpr double kMaxLag = 0.06;       // 0.06 s: largest IMU clock lag searched
constexpr double kLagStep = 0.0005;    // 0.0005 s: lag search step
constexpr double kMinCorr = 0.9;       // least correlation of gyro speed and pose turning rate
constexpr double kMinTurn = 0.3;       // 0.3 rad/s: least standard deviation of the turning rate for a clock fit
constexpr double kStill = 0.02;        // 0.02 rad/s: a window turning at most this fast is still
constexpr double kBin = 2.0;           // 2 s: device clock bin
constexpr size_t kBins = 30;           // device clock bins kept
constexpr int kMinBinSamples = 20;     // samples of a bin used for the clock map
constexpr double kFitEvery = 10;       // 10 s: time between two fits
constexpr double kNoise0 = 2.5e-4;     // (m/s)^2: window noise per axis
constexpr double kNoiseSpin = 0.022 * 0.022;  // (m/s)^2 per (rad/s)^2: window noise per axis per turning rate
constexpr double kSigOffNew = 0.15;    // 0.15 m/s^2: spread of an unknown offset. Factory calibrations leave up to 0.2.
constexpr double kSigOffKept = 0.05;   // 0.05 m/s^2: least spread of an offset read from gravity.json
// 600 s: warm-up time of a device from its first window.
constexpr double kWarm = 600, kQWarm = 7e-6, kQ = 4e-7;
constexpr double kQG = 3e-7;           // (m/s^2)^2 per s: drift of gravity in the reference frame
// Sideways error of the host's orientation of a device: spread 0.05 m/s^2 (0.3 deg), time constant 300 s.
constexpr double kSigTilt = 0.05, kTauTilt = 300;
constexpr double kSigGx = 0.5;         // 0.5 m/s^2 (3 deg): spread of the sideways part of gravity before data
constexpr double kKeepSd = 0.05;       // 0.05 m/s^2: offsets with at most this spread are written to gravity.json
constexpr double kApplySd = 0.25;      // 0.25 deg: a tilt with at most this spread is applied
// 4: a tilt of at least this many times its spread is applied before the spread is down to kApplySd. One device starts at
// 0.3 deg (kSigTilt) and takes about 230 s to reach kApplySd.
constexpr double kApplySds = 4;
constexpr double kStopFactor = 1.5;    // an applied tilt stops when it misses both limits by this factor
// 1200 s, 0.12 deg: a tilt applied for kHoldAfter with a spread of at most kHoldSd is held for the reference frame.
constexpr double kHoldAfter = 1200, kHoldSd = 0.12;
// 0.3 deg, 3: a held tilt is let go when a fit that could be applied (state 0) is further from it than kReleaseDeg and
// kReleaseSds times its spread: the reference frame turned (a driver that keeps relearning its room tilts it).
constexpr double kReleaseDeg = 0.3, kReleaseSds = 3;
constexpr double kMaxTilt = 10;        // 10 deg: largest tilt applied.
constexpr double kMaxGErr = 0.02;      // |G| within 2 % of g
constexpr double kSigG = 0.05;         // 0.05 m/s^2: spread of |G| before data
constexpr double kMovingSpin = 0.3;    // 0.3 rad/s: a window turning faster counts as moving
constexpr double kSaveEvery = 300;     // 300 s: least time between two writes of gravity.json
constexpr double kOffsetMove = 0.01;   // 0.01 m/s^2: a kept offset moving this far is written again
constexpr double kOffsetBetter = 0.8;  // a kept offset whose spread falls below this share is written again
// 0.1 deg per step, or kEase of the remaining angle when larger: easing of a tilt change.
constexpr double kSlew = 0.1 / kDeg, kEase = 0.25;
constexpr double kG = 9.80665;         // m/s^2
// 10 s, 20 s: the windows of a device are left out for kWakeSkip after kWakeGap without its windows.
constexpr double kWakeGap = 10, kWakeSkip = 20;
// Normalised innovation of a window (sum of squares over 3 axes): above kNisDrop the window is left out; above
// kNisRobust its noise is scaled up to bring it to kNisRobust.
constexpr double kNisDrop = 1000;
constexpr double kNisRobust = 16;

}  // namespace gravity
}  // namespace lhsync
