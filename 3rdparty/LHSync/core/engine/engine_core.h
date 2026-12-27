// EngineCore: the state and steps behind Engine (core/engine/engine.h).
#pragma once
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <functional>
#include <map>
#include <mutex>
#include <random>
#include <set>
#include <string>
#include <vector>

#include "core/math/mat.h"
#include "core/math/quat.h"
#include "core/math/vec.h"
#include "core/engine/constants.h"
#include "core/engine/headset_state.h"
#include "core/engine/transform.h"
#include "core/link/camera_frame.h"
#include "core/rig/rig.h"
#include "core/solve/solver.h"
#include "core/room/reference_frame.h"
#include "core/room/room_file.h"
#include "core/room/station.h"
#include "core/time/clock_sync.h"
#include "core/time/frame_grid.h"
#include "core/timing/pose_timing.h"
#include "core/track/pose_history.h"

namespace lhsync {

// A sighting as it goes to the solver, for measuring tools (core/engine/probe.h).
struct ProbeSighting {
  double t;
  int cam;
  V3 o, d;
  bool bright;
  double sr, head_deg_s;
};

struct CoreConfig {
  std::string dir;  // data folder (room.json, state.json); "" keeps no file
  bool per_headset = false;  // true: state.json per headset (SetHeadset); false: in dir
  bool arrival_clock = false;  // no round trips: the clock follows frame arrival, pose delay kPoseDelayArrival
  bool learn_timing = true;
  bool learn_grid = false;  // the frame period is learned even when the rig lists periods
};

class EngineCore {
  friend struct EngineProbe;

 public:
  EngineCore(CoreConfig cfg, EmitFn emit);
  ~EngineCore();
  // Link thread.
  bool SetCalibration(const std::string &json, std::string *err);
  void OnCameraFrame(double pc, const CameraFrame &frame);  // F lines of the headset part
  void OnPing(double pc_send, double pc_recv, double hs) { std::lock_guard<std::mutex> g(net_); clock_.AddPing(pc_send, pc_recv, hs); }
  void HeadsetReset();  // a new connection: the clock and the frame grid start over
  // Pose threads.
  void OnHmdPose(double t, const Quat &q, V3 p);
  // A head sample at its time on the headset's clock, the clock of the camera frames.
  bool OnHmdSample(double hs, const Quat &q, V3 p, double now, double *pc_out = nullptr);
  // Lighthouse controllers and trackers, raw lighthouse space.
  bool OnBodyPose(int dev, double t, V3 raw);
  // room: the stations come from a held room (the lighthouse driver keeps it fixed).
  void SetStationsRaw(const std::map<std::string, std::pair<V3, M3>> &raw, bool room = false);
  void SetChannels(const std::map<std::string, int> &ch);
  // The station source's origin name and room id (written to room.json), settled flag and epoch.
  void SetSourceInfo(const std::string &origin, const std::string &room, bool settled, uint64_t epoch) {
    settled_ = settled;
    std::lock_guard<std::mutex> g(raw_m_);
    origin_raw_ = origin;
    room_id_raw_ = room;
    epoch_raw_ = epoch;
  }
  void SetStreamer(const std::string &system);
  // The headset of this session (device id of its serial, model): state.json is kept per headset.
  void SetHeadset(const std::string &id, const std::string &model);  // id: device id of the serial, "" for none
  // 20 Hz. The transform for the lighthouse devices.
  Transform Tick(double now);
  bool WillStep(double now) const { return now - last_step_ >= kStepEvery; }
  void ForcePoseDelay(double e) { pose_delay_ = e; }
  // Worker thread. The frame the gravity filter levels: C (lighthouse space to the reference frame before the gravity
  // tilt), the frame's turn on top of it now, the reference frame's key.
  bool GravityFrame(M3 &C, M3 &turn, std::string &key);
  void SetGravity(bool on, const M3 &tilt) {  // worker thread, as Tick
    frame_.SetGravity(on, tilt);
    gravity_on_ = on;
  }
  void SetPaused(bool p) { paused_ = p; }
  // Drops the sightings, the alignment, the applied transform, the kept height and the headset's saved alignment.
  void Realign();
  // Realign, and drops the stations, the reference frame, its level and the measured station places; deletes room.json.
  void ResetRoom();
  // Status.
  struct Status {
    bool has_x = false, locked = false, cond = false, timing_learned = false;
    X4 x{};
    double med = -1, pose_delay = 0, rtt = 0, cam_fps = 0, spot_rate = 0, sight_rate = 0, lag_cm = 0, locked_for = -1;
    int head_still = 0;  // 1: still for 2 s; 2: frozen (kFrozen s while lamp spots move)
    int n = 0, nstations = 0;
    struct St { std::string serial; int support = 0; bool anchor = false, measured = false; double last_seen = -1, dist = 0; };
    std::vector<St> st;
  };
  Status GetStatus(double now);
  // The camera spots so far and what became of them.
  struct Spots { long frames = 0, seen = 0, used = 0, still = 0, fast = 0, big = 0, other = 0, dim = 0, unsettled = 0; };
  Spots spots() { std::lock_guard<std::mutex> g(net_); return spots_; }
  // The counts of to minus from as event fields.
  static void SpotFields(const Spots &from, const Spots &to, std::vector<Field> &f);
  const PoseHistory &poses() const { return poses_; }
  // Digest file: "F <n> <hash>" per processed camera frame, "T <t_ns> <hash>" per tick (FNV-1a, 16 hex digits).
  void SetDigest(FILE *f) { digest_ = f; }
  // Rig and traits in use; false before SetCalibration.
  bool Rig(CameraRig &rig, RigTraits &traits) {
    std::lock_guard<std::mutex> g(net_);
    rig = rig_;
    traits = traits_;
    return have_optics_;
  }
  // The camera readings averaged in the room file's level, and the tilt (deg) applied to lighthouse space, by the
  // cameras or the gravity filter.
  void Level(int &readings, double &tilt_deg) const {
    M3 C;
    V3 t;
    frame_.Rotation(C, t);
    readings = sfile_.level_n;
    tilt_deg = TiltDeg(C);
  }

 private:
  std::function<void(const ProbeSighting &)> probe_;  // measuring tools; empty: none
  FILE *digest_ = nullptr;
  long digest_frames_ = 0;
  struct FrameDigest {
    int cam = 0;
    double hs = 0, lag = 0, period = 0, grid_pc = 0;
    bool grid_lag = false, have_lag = false, mapped = false;
  } fd_;
  bool OnFrame(double pc, const CameraFrame &frame);
  Transform TickStep(double now);
  void DigestFrame();
  void DigestTick(double now, const Transform &out);
  CoreConfig cfg_;
  EmitFn emit_;
  std::mutex net_;  // link-side state: rig, clock, frame grid, timing records
  CameraRig rig_;
  RigTraits traits_;
  bool have_optics_ = false;
  ClockSync clock_;
  FrameGrid grid_;
  std::vector<double> grid_periods_;  // the frame grid's listed periods (s); empty: learned
  std::map<int, double> grid_logged_;  // frame periods as last reported, per camera
  PoseHistory poses_;
  RoomFile::LoadResult room_load_ = RoomFile::LoadResult::Missing;
  int room_line_ = 0;
  RoomFile sfile_;
  std::string origin_ = "runtime", room_id_;  // Tick's copy of the snapshot's origin and room id
  void SaveRoom();
  ReferenceFrame frame_;
  void FrameChanged(const ReferenceFrame::Change &c);
  Solver solver_;
  PoseTiming timing_;
  std::atomic<double> pose_delay_{kPoseDelayDefault};
  std::atomic<bool> timing_learned_{false};
  std::atomic<int> hmd_src_{0};  // the head poses lately: 1 from the host, 2 head samples on the headset's clock
  int hmd_said_ = 0;
  std::string streamer_;
  std::map<std::string, double> timings_;  // pose delay per streamer (state.json)

  std::mutex raw_m_;
  std::map<std::string, std::pair<V3, M3>> raw_;
  std::map<std::string, int> channels_;
  bool room_raw_ = false;
  bool gravity_on_ = false;  // the gravity filter's level is applied (SetGravity)
  std::string origin_raw_ = "runtime", room_id_raw_;
  uint64_t epoch_raw_ = 0, epoch_ = 0;  // the source's epoch: as set, and as Tick last saw it
  bool have_epoch_ = false;
  std::map<std::string, V3> epoch_places_;  // each station's raw place when Tick saw the epoch_ first
  // Held room: each station's steady place (reference frame before the level), the mean of the places its source gave
  // at the last kSteadySteps settled solver steps.
  struct Steady { V3 p; double n = 0; int off = 0; };
  std::map<std::string, Steady> steady_;
  std::map<std::string, std::pair<V3, M3>> placed_;  // the stations as the solver gets them: raw_, steady places in a held room
  void SteadyStep(const std::map<std::string, std::pair<V3, M3>> &raw, bool room);
  std::atomic<bool> settled_{true};  // false: camera spots are counted as unsettled and not used
  std::map<std::string, V3> saved_stations_;  // saved station positions in headset space (state.json)
  bool seeded_ = false, have_applied_ = false, paused_ = false, locked_ = false;
  X4 applied_{};
  double last_step_ = 0, last_save_ = 0, last_timing_ = 0, last_level_ = 0, lock_time_ = -1;
  double level_read_ = -1e9;  // time of LevelStep's last reading
  bool level_far_ = false;    // LevelStep's last reading lay over kLevelJump from the level; level_far_tilt_: its tilt
  M3 level_far_tilt_;
  double split_said_ = -1e18;  // time of the last timing.unsure event
  double timing_said_ = NAN;   // pose delay of the last timing.estimate event (s)
  int brk_seen_ = 0, resets_seen_ = 0;
  StepStat last_st_;
  std::atomic<long> nframes_{0};
  Spots spots_;  // under net_
  std::map<int, std::vector<std::pair<double, double>>> prev_big_;  // under net_: each camera's last steady lights
  long img_moved_ = 0, img_still_ = 0;  // under net_: of those, moved and still while the head pose is still
  // Under net_: short frames waiting for their head pose (kPoseWait), in arrival order.
  struct Shot { double pc, t, hg, grid_pc; int cam; bool have_lag; std::vector<Spot> bl; };
  std::deque<Shot> waiting_;
  void Use(const Shot &f);  // under net_
  double still_since_ = -1;
  bool frozen_said_ = false;
  double rate_t_ = 0, cam_fps_ = 0, spot_rate_ = 0, sight_rate_ = 0;
  long rate_f_ = 0;
  Spots rate_sp_;
  double sum_t_ = -1;  // without a lock: start of the spots.acquiring period (< 0: locked)
  Spots sum_sp_;
  int sum_n_ = 0;
  double fit_t_ = -1;  // locked: start of the fit report period (< 0: not locked)
  std::map<std::string, double> fit_worst_;  // each station's worst median miss in it
  X4 saved_x_{};  // the alignment state.json holds; rewritten when the alignment moves
  std::map<std::string, V3> saved_cs_;
  std::map<std::string, double> saved_timings_;
  bool has_saved_ = false;
  std::mutex st_m_;
  struct BodyS { double t; int dev; V3 p; };  // raw lighthouse space
  std::mutex body_m_;
  std::deque<BodyS> body_;  // the last ACQ_WIN s
  std::map<int, double> body_last_;
  double BodyDist(const X4 &x);
  double BodyMotion(const X4 &x, double &moved);

  void LoadState();
  // state.json: headsets/<model>-<id>/state.json once the headset is known; dir/state.json for the tools.
  std::string state_path_, state_name_;  // state.json: path, and the name events give
  bool state_invalid_ = false;          // state.json did not parse: renamed before the next write
  std::mutex hs_m_;
  std::string hs_pending_, hs_key_;  // the headset SetHeadset named; Tick's current one
  std::atomic<bool> hs_new_{false};
  void ApplyHeadset();
  void ApplyTiming();  // pose_delay_ of the current streamer from timings_, or the default (st_m_ held)
  void LeaveRoom();
  void ClearAlignment();
  void Retime(double old_e, double new_e);
  bool CarryJump(const PoseBreak &pb);
  void DropBefore(double t);
  // raw: the stations as the source gives them (the frame follows these); placed_: as the solver gets them.
  void LevelStep(const std::map<std::string, std::pair<V3, M3>> &raw, double now);
  void LayoutStep(const std::map<std::string, std::pair<V3, M3>> &raw, double now);
  int frame_resets_ = 0;   // room.reset and room.changed so far: each can give another frame under the same anchor
  std::string left_seen_;  // the station the layout fit leaves out, since left_since_
  // Since when no fit holds, since when the frame tilts off level (-1: not).
  double left_since_ = 0, bad_since_ = -1, tilt_since_ = -1;
  void RoomStep(const std::map<std::string, std::pair<V3, M3>> &raw, double now);
  bool FollowRoom(const std::map<std::string, std::pair<V3, M3>> &raw);
  // A station's own mean change against its place (m, rad).
  struct Own { V3 p, turn; double n = 0; };
  std::map<std::string, Own> own_;
  M3 turn_said_;  // the frame's turn at the last room.map_moved event
  std::map<std::string, V3> room_said_;  // each station's place when its room.map_station_moved event went out
  double room_saved_ = -1e18;
  bool room_dirty_ = false;
  void LevelCheck(double now);
  double last_check_ = 0;
  // Two-station fitted rooms: the second station's place (RoomFile::place) from the cameras.
  bool TwoStations(const std::map<std::string, std::pair<V3, M3>> &raw, std::string &other) const;
  void PlaceStep(const std::map<std::string, std::pair<V3, M3>> &raw, double now);
  struct PlaceM { double t0, t1, d, h, sd_d, sd_h; };
  std::map<std::string, std::vector<PlaceM>> place_sess_;  // this session's measurements; of overlapping ones the better stays
  std::map<std::string, RoomFile::Place> place_prior_;  // kept by earlier sessions
  std::map<std::string, int> place_off_;  // measurements in a row far off the kept place
  double last_place_ = 0, place_saved_ = -1e18;
  void SaveState(const X4 &x, const std::map<std::string, V3> &cs, bool force = false);  // force: also when unchanged
  bool Seed(const std::map<std::string, V3> &raw, X4 &x, double &miss);
};

}  // namespace lhsync
