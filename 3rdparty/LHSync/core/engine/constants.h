// Thresholds of the engine (core/engine). Times in s, distances in m.
#pragma once
#include <cstddef>

namespace lhsync {

// Steps of Tick.
constexpr double kStepEvery = 1.0;           // s between solver steps.
constexpr int kLockInliers = 10;             // inliers. Locked: two stations with this many fitting sightings each.
constexpr double kSeedMiss = 0.05;           // m. Largest station mismatch of a seed from saved station positions.
constexpr double kStateSaveMed = 0.3;             // deg. state.json is written with a pinned fit's median miss under this.
constexpr double kStateSaveEvery = 10.0;          // s. state.json is written at most this often.
constexpr double kTimingMed = 0.4;           // deg. A pose delay estimate runs with a pinned fit's median miss under this.
constexpr double kTimingEvery = 15.0;        // s between pose delay estimates.
constexpr double kTimingSay = 0.001;         // s. A pose delay this far from the last reported one is reported (timing.estimate).
constexpr double kTimingUnsureEvery = 300.0;  // s between timing.unsure events.
constexpr double kPoseDelayMin = -0.05;      // s. Smallest pose delay taken.
constexpr double kPoseDelayMax = 0.12;       // s. Largest pose delay taken.
constexpr double kFitReportEvery = 300.0;    // s between align.fit_report events while locked.
constexpr double kAcquiringFirst = 60.0;     // s without a lock before the first spots.acquiring event.
constexpr double kAcquiringEvery = 300.0;    // s between later spots.acquiring events.
constexpr size_t kMeterMin = 20;             // sightings. The drift meter reports with this many per value.
constexpr double kLevelStepEvery = 10.0;     // s between calls of the camera level step.
constexpr double kLevelCheckEvery = 60.0;    // s between two-station level readings (level.axis).
constexpr double kRateEvery = 2.0;           // s between updates of the camera and spot rates of the status.
constexpr double kStillFps = 5.0;            // frames/s. The frozen check runs with camera frames above this rate.
constexpr double kApartMin = 1.0;            // m. Two stations closer than this horizontally give no axis, place or level reading.
constexpr double kLevelAgreeSigmas = 3.0;    // standard deviations. A level.axis tilt within this of zero agrees.
constexpr double kRoomSaveEvery = 60.0;      // s. A held room's moved stations are written to room.json at most this often.

// Lighthouse devices worn or held (EngineCore::BodyDist, BodyMotion).
constexpr double kBodyEvery = 0.1;     // s. One position per device is kept per this interval.
constexpr size_t kBodyMin = 20;        // positions. Fewer give no distance and no motion.
constexpr double kBodyStep = 0.25;     // s. Motion is compared over steps of this length.
constexpr double kBodyStepMax = 0.5;   // s. A step between two kept positions longer than this is skipped.

// Frame timing and pose delay.
constexpr double kLagFallback = 0.005;       // s. Poll lag taken off a frame time while the frame grid is unknown.
constexpr double kPoseDelayArrival = 0.020;  // s. Pose delay with the arrival clock (recordings without round trips).
constexpr double kPoseDelayDefault = 0.015;  // s. Pose delay with the round-trip clock before one is learned.
constexpr double kPoseWait = 0.1;  // s. A camera frame waits this long for the head pose after its pose time.

// Sightings.
constexpr double kWmax = 60.0;  // deg/s. Spots while the head turns faster are not used.
constexpr int kLampPx = 20;     // px. Blobs this large are steady lights for the frozen-pose check.
constexpr double kFrozen = 10.0;  // s. A head pose unchanged this long while lamp spots move is frozen.

// Reference frame (fitted room): for kLayoutMoved the layout fit leaves a station out, misses by over kMoved, or tilts
// the frame over kMaxRot: the frame is set again.
constexpr double kLayoutMoved = 30.0;  // s

// A new epoch of the station source drops the sightings when a station lies kEpochMoved from its place at the last
// epoch.
constexpr double kEpochMoved = 0.05;  // m

// Held room: a station stands at its steady place, the mean of the places its source gave at the last kSteadySteps
// settled solver steps.
constexpr double kSteadySteps = 1800;
constexpr double kSteadyMoved = 0.02;  // m
constexpr int kSteadyHeld = 60;

// Held room: a station moved kRoomSay since its last room.map_station_moved event is reported again.
constexpr double kRoomSay = 0.02;  // m
// Held room: a station has a new place when its own change, averaged over kOwnSteps steps, exceeds kOwnMoved or
// kOwnTurned.
constexpr double kOwnSteps = 20;
constexpr double kOwnMoved = 0.003;  // m
constexpr double kOwnTurned = 0.04;  // deg
// A held room turned this far since its last room.map_moved event is reported again.
constexpr double kRoomSayTurn = 0.2;  // deg

// Two-station rooms: the second station's distance and height from the anchor, measured by the cameras every
// kPlaceEvery.
constexpr double kPlaceEvery = 30.0;  // s
constexpr double kPlaceEveryFirst = 5.0;  // s. Interval until the session's first measurement that counts.
constexpr double kPlaceSdD = 0.015;   // m
constexpr double kPlaceSdH = 0.010;   // m
constexpr double kPlaceMoved = 0.05;  // m
constexpr int kPlaceCells = 30;
// One session's place is never known better than kPlaceSessD, kPlaceSessH; the kept place never better than
// kPlaceFloor; each session widens it by kPlaceAge.
constexpr double kPlaceSessD = 0.012;  // m
constexpr double kPlaceSessH = 0.008;  // m
constexpr double kPlaceFloor = 0.003;  // m
constexpr double kPlaceAge = 0.003;    // m
constexpr double kPlaceSigmas = 4.0;   // standard deviations. A measurement this far and kPlaceMoved off the kept place is off.
constexpr double kPlaceSay = 0.01;     // m. A kept place that moves this far is reported (place.measured).
constexpr double kPlaceSaveMoved = 0.001;  // m. A kept place that moves this far is written to room.json.
constexpr double kPlaceSaveEvery = 60.0;   // s. A moved kept place is written at most this often.

// Slew: a correction moves lighthouse devices at the head by at most kSlewStill per s, plus kSlewTurn per degree the
// head turns and kSlewWalk of the distance it moves.
constexpr double kSlewStill = 0.005;  // m/s
constexpr double kSlewTurn = 0.0005;  // m/deg
constexpr double kSlewWalk = 0.05;    // m/m
constexpr double kJumpApply = 0.25;   // m

// Camera level (EngineCore::LevelStep).
constexpr double kLevelSettle = 5.0;   // s
constexpr double kLevelBody = 1.0;     // m
constexpr double kLevelEvery = 60.0;   // s
constexpr int kLevelMemory = 60;       // readings
constexpr double kLevelJump = 0.6;     // deg
constexpr double kLevelMaxHeld = 10.0;  // deg
// A reading whose spread (Solver::LevelR::sd) exceeds kLevelSd is left out.
constexpr double kLevelSd = 0.15;      // deg

// A head pose break over a gap shorter than kBrkJumpGap is a jump: the sightings, the alignment and the held heights
// move with the headset space.
constexpr double kBrkJumpGap = 0.2;  // s
constexpr double kJumpVelSpan = 0.02;  // s. The pose before a jump moves on by its motion over this span before it.

// Status.
constexpr double kCameraTimeout = 2.0;  // s without a camera frame: state NoCameras
constexpr double kTrackedAge = 2.0;     // s. A lighthouse device with a pose this recent is tracked.
constexpr double kNearHead = 1.0;       // m. A tracked device this close to the head is worn.

}  // namespace lhsync
