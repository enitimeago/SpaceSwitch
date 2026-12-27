// Thresholds of the solver. Angles of uppercase names are degrees unless the name says rad; distances metres.
#pragma once
#include <cstddef>

#include "core/math/vec.h"

namespace lhsync {

// Sightings.
constexpr double kMaxSource = 0.008;  // m^2. A blob whose solid angle times squared distance is larger is no station dot.
constexpr int kBright = 250;          // peak value. Blobs at or above it are bright: station dots or lamps.
constexpr double kKeep = 600.0;       // s of rays and short frames kept.

// The running fit.
constexpr double GATE = 2.0;      // deg. Rays within this of a station take part in a fit.
constexpr double INLIER = 0.5;    // deg. Rays within this of a station are inliers.
constexpr double TAU = 60.0;      // s. Time constant of the weight of a ray by age.
constexpr double WIN = 300.0;     // s of rays in the running fit.
constexpr double JUMP = 1.0;      // deg. A rise of the median miss of new sightings over older ones larger than this is a jump.
constexpr double ACQ_WIN = 60.0;  // s of rays an acquisition uses.
constexpr double ACQ_COLD = 300.0;  // s of rays an acquisition uses before the first alignment.
constexpr int ACQ = 12;           // thinned support an acquisition needs.
constexpr int TIGHT_N = 6;        // sightings within TIGHT_DEG an acquisition needs in place of ACQ.
constexpr double TIGHT_DEG = 0.2;  // deg.
constexpr double FSCALE = 0.003;   // rad. Scale of the soft-L1 loss of a ray's miss.
constexpr double SIG_YAW = 0.5 / kDeg;   // rad. Prior of a fit step's yaw.
constexpr double SIG_T = 0.05;           // m. Prior of a fit step's translation.
constexpr double SIG_R = 0.1 / kDeg;     // rad. Spread of one ray's direction in the conditioning of a fit.
constexpr double COND_YAW = 0.1 / kDeg;  // rad. A fit pins yaw when its standard deviation is under this.
constexpr double COND_T = 0.01;          // m. A fit pins translation when its standard deviation is under this.

// Steps of the solver (Solver::Step). Distances between alignments are the largest station displacement (Apart).
constexpr double kJumpRecent = 4.0;   // s. Sightings this recent are compared with older ones for a jump.
constexpr size_t kJumpMin = 20;       // sightings of each group a jump test needs.
constexpr size_t kStationMedMin = 20;  // sightings within GATE a station's median miss needs.
constexpr int kLockScore = 10;        // score. A fit with this much support holds a height (kept height).
constexpr size_t kDotMin = 200;       // sightings. The dots' size is taken from this many while locked.
constexpr double kDotSay = 0.25;      // share. A dot size this far from the last reported one is reported.
constexpr double kAcqEvery = 3.0;     // s between acquisitions without a lock.
constexpr double kAcqEveryLocked = 10.0;  // s between acquisitions while locked.
constexpr double kFar = 1.0;          // m. A candidate this far from the current fit is far.
// A candidate replaces the current fit with support over kBeat times the current support plus kBeatMargin.
constexpr int kBeat = 2;
constexpr int kBeatMargin = 5;
// A station is on a lamp when its sightings of large blobs exceed kLampBeat times its dot sightings plus
// kLampBeatMargin.
constexpr int kLampBeat = 2;
constexpr int kLampBeatMargin = 5;
constexpr double kRefusedSayEvery = 60.0;  // s between align.candidate_refused events.
constexpr size_t kStarvedMin = 200;   // rays. A room is starved with this many recent rays and under 1/kStarvedRatio bright.
constexpr size_t kStarvedRatio = 20;
constexpr size_t kAcqMinRays = 30;    // bright rays an acquisition needs.
// Of two acquisition candidates with the same score, the later one replaces the earlier one when its sightings within
// TIGHT_DEG at all stations together exceed kAcqTieTight times the earlier one's.
constexpr int kAcqTieTight = 2;
constexpr double kTurnMiss = 0.5;     // m. Largest difference in spacing or height of two station pairs that can swap.
constexpr double kMirrorSame = 0.3;   // m. A mirror fit this close to the best fit is the same fit.
// s an undecided mirror tie without a current fit waits. The rotor check needs up to 50 s at the Quest's frame rate.
constexpr double kMirrorWait = 60.0;

// The camera level (Solver::Level, Solver::LevelAxis).
constexpr double SIG_LEVEL = 1.0 / kDeg;   // rad. Prior of the tilt step.
constexpr double COND_LEVEL = 0.1 / kDeg;  // rad. The sightings pin the tilt when its standard deviation is under this.
constexpr double LEVEL_MED = 0.3;          // deg. Largest median miss of a level reading.
constexpr int LEVEL_STATIONS = 3;          // stations with LEVEL_CELLS inlier cells a level reading needs.
constexpr int LEVEL_CELLS = 3;
// A level reading's spread: the sightings in LEVEL_SLICES time slices, each with LEVEL_SLICE_RAYS or more, fitted
// alone; LEVEL_SLICES_MIN or more fits needed.
constexpr int LEVEL_SLICES = 4;
constexpr int LEVEL_SLICES_MIN = 3;
constexpr size_t LEVEL_SLICE_RAYS = 50;

// The drift meter: a sighting's miss is measured again kMeterAfter s after it came.
constexpr double kMeterAfter = 30.0;  // s

// The channel check (Solver::CheckIdentity): every kIdEvery s and at the step after a new alignment.
constexpr double kIdEvery = 10.0;   // s
constexpr double kSwapGain = 0.10;  // score
constexpr double kNamed = 0.05;     // score
constexpr double kSwapFit = 0.7;    // share of the support
constexpr double kSwapClear = 0.30;  // score. A gain this large switches without the kSwapFit support.

// The layout check (Solver::CheckLayout), three or more stations: every kLayoutEvery s.
constexpr double kLayoutEvery = 30.0;  // s
namespace layout_check {
constexpr double kVox = 0.10;   // m. Voting cell of the search for a station's place.
constexpr double kNear = 1.0;   // deg. A sighting within this of a station's place is at that place.
constexpr double kPar = 10.0;   // deg. Parallax a found place needs (90th percentile of the ray angles).
constexpr int kView = 200;      // short frames a station is in view of before it is checked.
constexpr int kLight = 60;      // bright sightings at no station's place the search needs.
}  // namespace layout_check

// The lighthouse devices worn or held (Solver::BodyFavours).
constexpr double kBodyNear = 1.0;   // m
constexpr double kBodyGap = 1.0;    // m
constexpr double kBodyMoved = 2.0;  // m
constexpr double kBodyCorr = 0.2;   // correlation
constexpr double kMotionMoved = 1.0;  // m. Head path Solver::MotionDenies needs.
constexpr double kMotionCorr = 0.6;   // correlation at the best yaw it needs.

// The kept height: the time the locked and pinned fit held each height (kHeightBin steps).
constexpr double kHeightBin = 0.05;    // m
constexpr double kHeightTol = 0.2;     // m
// A candidate within kReturnNear (largest station displacement) of the alignment before a carried jump returns to it.
constexpr double kReturnNear = 0.3;    // m
constexpr double kHeightKeep = 120.0;  // s

// Realign: candidates within kRefuseNear (largest station displacement) of the dropped alignment are refused for
// kRefuseTime; acquisitions pick the best candidate outside it when its support is at least the best refused one's.
constexpr double kRefuseNear = 0.3;    // m
constexpr double kRefuseTime = 600.0;  // s
constexpr int kRefuseWins = 3;

// Triangulation (Solver::Triangulate).
namespace triangulate {
constexpr double kTriSig = 0.25 / kDeg;  // rad. Spread of one ray, scaled up by the rays per head cell.
constexpr double kPick = 1.0 / kDeg;     // rad. Rays within this of the place found are used.
constexpr double kIn = 0.5;              // deg. Inlier gate of the rays taken for a station.
constexpr double kCell = 0.05;           // m. Head cell.
}  // namespace triangulate

}  // namespace lhsync
