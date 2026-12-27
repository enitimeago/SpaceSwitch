// Engine: the alignment of raw lighthouse space to headset space (yaw and translation) from base station laser flashes
// seen by the headset's tracking cameras.
#pragma once
#include <cstdio>
#include <memory>
#include <string>

#include "core/engine/recorder.h"
#include "core/engine/status.h"
#include "core/engine/transform.h"
#include "core/link/camera_frame.h"
#include "core/math/mat.h"
#include "core/math/quat.h"
#include "core/math/vec.h"
#include "core/room/station_snapshot.h"
#include "core/util/event.h"

namespace lhsync {

// The headset a session talks to, from its hello.
struct HeadsetIdentity {
  std::string id;        // device id of the headset's serial (core/util/device_id.h); "" when the hello has none
  std::string model;     // model name; "" unknown
  std::string firmware;
  std::string part;      // version of the headset part; "" for parts older than 2.0
};

class Engine {
 public:
  struct Config {
    std::string data_dir;           // folder of room.json and headsets/<model>-<id>/state.json; "" keeps no file
    bool per_headset_state = true;  // false: state.json lies in data_dir (tools)
    bool arrival_clock = false;     // recordings without clock round trips: the clock follows frame arrival times
    bool learn_timing = true;       // the pose delay is learned
    bool learn_grid = false;        // the frame period is learned even when the rig lists periods (tools)
  };

  // events outlives the engine. Its OnEvent is called from every thread that calls the engine.
  Engine(Config config, EventSink &events);
  ~Engine();
  Engine(const Engine &) = delete;
  Engine &operator=(const Engine &) = delete;

  // Link thread. The calibration payload of a C line.
  bool SetRig(const std::string &payload, std::string *error);
  void OnCameraFrame(double pc_recv, const CameraFrame &frame);
  // A clock round trip: PC times of the P line's sending and the Q line's arrival, the headset's CLOCK_MONOTONIC (s).
  void OnClockSample(double pc_send, double pc_recv, double headset_s);
  // A new connection: the clock and the frame grid start over.
  void OnLinkReset();

  // Any thread.
  void SetHeadset(const HeadsetIdentity &headset);
  // nullptr: none. The recorder outlives the engine or is reset to nullptr first.
  void SetRecorder(Recorder *recorder);

  // Pose threads.
  void OnHeadPose(double t, const Quat &q, V3 p);
  // A head sample at its time on the headset's clock.
  bool OnHeadSample(double headset_s, const Quat &q, V3 p, double now);
  // A lighthouse controller's or tracker's position in raw lighthouse space.
  void OnBodyPose(int device, double t, V3 raw);

  // Worker thread.
  void SetStations(const StationSnapshot &stations);
  void SetStreamer(const std::string &id);
  // The frame the gravity filter levels: C (lighthouse space to the reference frame as the anchor alone places it), the
  // frame's turn on top of it now, and the reference frame's key.
  bool GravityFrame(M3 &C, M3 &turn, std::string &key);
  void SetGravity(bool on, const M3 &tilt);
  // 20 Hz. The transform to apply now.
  Transform Tick(double now);
  void SetPaused(bool paused);
  // Drops the sightings, the alignment, the applied transform, the kept height and the headset's saved alignment.
  void Realign();
  // Realign, and deletes room.json: the reference frame, the level and the measured station places.
  void ResetRoom();
  EngineStatus GetStatus(double now);

  // Tools (lhsync_replay).
  void SetDigest(FILE *f);
  // The Tick at now runs a solver step (1 s or more after the last one).
  bool WillStep(double now) const;
  // Sets the pose delay (s) until the next estimate.
  void ForcePoseDelay(double s);
  // The camera spots so far and what became of them, one line.
  std::string SpotSummary();

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace lhsync
