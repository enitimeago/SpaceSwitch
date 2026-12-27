// The simulator: what a headset part and a host deliver for a scenario, fed to an Engine in time order, and the
// engine's transform against the true alignment.
#pragma once
#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "core/link/camera_frame.h"
#include "core/math/mat.h"
#include "core/math/quat.h"
#include "core/math/vec.h"
#include "core/rig/rig.h"
#include "core/room/station_snapshot.h"
#include "tools/sim/scenario.h"

namespace lhsync {
namespace sim {

// A similarity transform: p' = s * R * p + t.
struct Sim3 {
  M3 R;
  V3 t;
  double s = 1;
  V3 Apply(V3 p) const { return s * (R * p) + t; }
  Sim3 Inverse() const;
};
Sim3 operator*(const Sim3 &a, const Sim3 &b);  // a after b

// Head pose in world: position, headset rotation (headset -> world; -z forward, +y up).
struct HeadPose {
  V3 p;
  M3 R;
};

// Numbers of one run. Times in s from the start; NaN where a value does not exist.
struct Metrics {
  double first_lock_s = NAN;      // first tick with the engine locked
  double error_60s_cm = NAN;      // at 2 m from the head, at 60 s; NaN without an applied transform then
  double error_60s_deg = NAN;
  double error_end_cm = NAN;
  double error_end_deg = NAN;
  double off_10cm_s = 0;          // s with an applied transform more than 10 cm off
  double max_error_after_lock_cm = NAN;
  double recover_s = NAN;         // s from the last move of headset space to an error of 2 cm or less
  bool has_space_move = false;    // the scenario moves headset space (recenter, break with a move)
  bool has_tilt = false;          // the scenario has an IMU or a tilt of raw lighthouse space
  double tilt_error_60s_deg = NAN;  // angle between the engine's and the true up direction in raw space, at 60 s
  double tilt_error_end_deg = NAN;
  bool has_clock = false;         // the scenario stalls clock round trips
  double clock_error_max_ms = NAN;  // largest |engine clock mapping - truth| after kClockSkip s
  double clock_over_1ms_s = 0;      // s after kClockSkip with |engine clock mapping - truth| over 1 ms
  std::string state_end;          // EngineStateName at the end
  int ticks = 0;
  int frames = 0;                 // camera frames delivered
  int spots = 0;                  // spots delivered
};

struct RunOptions {
  std::string out_path;    // recording; "" none
  std::string truth_path;  // ground truth; "" none
  std::string xf_path;     // the applied transform every 5th tick, as lhsync_replay --xf writes it; "" none
  std::string digest_path; // the engine digest, as lhsync_replay --digest writes it; "" none
};

class Simulator {
 public:
  Simulator();
  ~Simulator();
  Simulator(const Simulator &) = delete;
  Simulator &operator=(const Simulator &) = delete;

  // rig_text: the lhsync_rig document. false: *error holds the reason.
  bool Init(const Scenario &scenario, const std::string &rig_text, std::string *error);

  // Runs the scenario through an Engine. false: *error holds the reason (a file that cannot be written).
  bool Run(const RunOptions &options, Metrics &metrics, std::string *error);

  // Parts of the model, for the unit tests.
  const CameraRig &rig() const;
  const RigTraits &traits() const;
  // The cameras that frames are made for (used cameras of the rig).
  std::vector<int> Cameras() const;
  // Exposure times (s) of camera cam in [t0, t1): short frames, and with the long frames of the cadence.
  void FrameTimes(int cam, double t0, double t1, std::vector<double> &shorts, std::vector<double> &longs) const;
  double ShortPeriod() const;
  // true when station k's rotor phase at time te lies in the seen part of its turn.
  bool RotorSees(size_t k, double te) const;
  // Pixel of station k in camera cam with the head at pose h (world), before noise; false when the station is not in
  // view (behind the camera, outside the image, outside the station's cone or range).
  bool StationPixel(size_t k, int cam, const HeadPose &h, double &px, double &py) const;
  // The short frame camera cam exposes at te, as the headset part reports it (spots, noise, frame time).
  CameraFrame MakeShortFrame(int cam, double te);
  // The head's true pose at time t (world).
  HeadPose Head(double t) const;
  // The true transform from raw lighthouse space to headset space at time t.
  Sim3 TrueAlignment(double t) const;
  // The station snapshot as the station source gives it at time t.
  StationSnapshot Snapshot(double t);

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

// Metrics as one JSON object.
std::string MetricsJson(const std::string &scenario, uint64_t seed, const Metrics &m);

}  // namespace sim
}  // namespace lhsync
