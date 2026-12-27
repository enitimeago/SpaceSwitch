#include "core/engine/engine.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <map>
#include <mutex>

#include "core/engine/record_lines.h"
#include "core/engine/engine_core.h"
#include "core/engine/probe.h"
#include "core/link/protocol.h"
#include "core/math/linalg.h"
#include "core/util/fnv.h"
#include "core/util/json.h"
#include "core/rig/rig.h"
#include "core/util/strings.h"

namespace lhsync {

const char *EngineStateName(EngineState s) {
  switch (s) {
    case EngineState::Paused: return "paused";
    case EngineState::NoCameras: return "no_cameras";
    case EngineState::NoStations: return "no_stations";
    case EngineState::Settling: return "settling";
    case EngineState::Acquiring: return "acquiring";
    case EngineState::Aligned: return "aligned";
  }
  return "acquiring";
}

const char *HeadMotionName(HeadMotion m) {
  switch (m) {
    case HeadMotion::Still: return "still";
    case HeadMotion::Frozen: return "frozen";
    default: return "moving";
  }
}

const char *LevelSourceName(LevelSource s) {
  switch (s) {
    case LevelSource::Cameras: return "cameras";
    case LevelSource::Imu: return "imu";
    default: return "none";
  }
}


struct Engine::Impl {
  EventSink &events;
  std::atomic<double> now{0};  // s, newest time of any input
  std::unique_ptr<EngineCore> core;

  std::mutex rec_m;
  Recorder *recorder = nullptr;

  std::mutex snap_m;
  StationSnapshot snapshot;
  std::string snapshot_text;  // S line of the last recorded snapshot

  std::mutex body_m;
  struct Body {
    double t;
    V3 raw;
  };
  std::map<int, Body> bodies;

  std::atomic<double> last_frame{-1};
  std::atomic<bool> paused{false}, gravity{false};

  std::mutex st_m;
  Transform last_xf;
  bool status_seen = false, was_locked = false;
  double lock_change = 0;
  HeadMotion head = HeadMotion::Moving;
  double head_change = 0;

  explicit Impl(EventSink &e) : events(e) {}

  void Emit(const char *code, std::vector<Field> fields) { events.OnEvent({now.load(), code, std::move(fields)}); }
  void Record(double t, const std::string &line) {
    std::lock_guard<std::mutex> g(rec_m);
    if (recorder) recorder->Write(t, line);
  }
  void RecordState(double t, const char *key, const std::string &line) {
    std::lock_guard<std::mutex> g(rec_m);
    if (recorder) recorder->WriteState(t, key, line);
  }
  bool Recording() {
    std::lock_guard<std::mutex> g(rec_m);
    return recorder != nullptr;
  }
  void Seen(double t) {
    if (t > now.load()) now = t;
  }
};

Engine::Engine(Config config, EventSink &events) : impl_(new Impl(events)) {
  CoreConfig cfg;
  cfg.dir = config.data_dir;
  cfg.per_headset = config.per_headset_state;
  cfg.arrival_clock = config.arrival_clock;
  cfg.learn_timing = config.learn_timing;
  cfg.learn_grid = config.learn_grid;
  Impl *impl = impl_.get();
  impl_->core.reset(new EngineCore(cfg, [impl](const char *code, std::vector<Field> f) { impl->Emit(code, std::move(f)); }));
}

Engine::~Engine() = default;

bool Engine::SetRig(const std::string &payload, std::string *error) {
  if (!impl_->core->SetCalibration(payload, error)) return false;
  CameraRig rig;
  RigTraits traits;
  impl_->core->Rig(rig, traits);
  std::lock_guard<std::mutex> g(impl_->rec_m);
  if (impl_->recorder) impl_->recorder->SetRig(impl_->now.load(), WriteLhsyncRig(rig, traits));
  return true;
}

void Engine::OnCameraFrame(double pc_recv, const CameraFrame &frame) {
  pc_recv = StampTime(pc_recv);
  impl_->Seen(pc_recv);
  impl_->last_frame = pc_recv;
  if (impl_->Recording()) impl_->Record(pc_recv, FormatFrame(frame));
  impl_->core->OnCameraFrame(pc_recv, frame);
}

void Engine::OnClockSample(double pc_send, double pc_recv, double headset_s) {
  impl_->Seen(pc_recv);
  if (impl_->Recording()) impl_->Record(pc_recv, ClockLine(pc_send, pc_recv, headset_s));
  impl_->core->OnPing(pc_send, pc_recv, headset_s);
}

void Engine::OnLinkReset() { impl_->core->HeadsetReset(); }

void Engine::SetHeadset(const HeadsetIdentity &headset) { impl_->core->SetHeadset(headset.id, headset.model); }

void Engine::SetRecorder(Recorder *recorder) {
  CameraRig rig;
  RigTraits traits;
  bool have = impl_->core->Rig(rig, traits);
  std::lock_guard<std::mutex> g(impl_->rec_m);
  impl_->recorder = recorder;
  if (recorder && have) recorder->SetRig(impl_->now.load(), WriteLhsyncRig(rig, traits));
  {
    std::lock_guard<std::mutex> s(impl_->snap_m);
    impl_->snapshot_text.clear();
  }
}

void Engine::OnHeadPose(double t, const Quat &q, V3 p) {
  t = StampTime(t);
  impl_->Seen(t);
  impl_->core->OnHmdPose(t, q, p);
  if (impl_->Recording()) impl_->Record(t, PoseLine(q, p));
}

bool Engine::OnHeadSample(double headset_s, const Quat &q, V3 p, double now) {
  impl_->Seen(now);
  double pc = 0;
  if (!impl_->core->OnHmdSample(headset_s, q, p, now, &pc)) return false;
  if (impl_->Recording()) impl_->Record(pc, PoseLine(q, p));
  return true;
}

// The positions the core keeps are the engine's input: the status counts them and the recorder writes them.
void Engine::OnBodyPose(int device, double t, V3 raw) {
  t = StampTime(t);
  if (!impl_->core->OnBodyPose(device, t, raw)) return;
  impl_->Seen(t);
  {
    std::lock_guard<std::mutex> g(impl_->body_m);
    impl_->bodies[device] = {t, raw};
  }
  if (impl_->Recording()) impl_->Record(t, BodyLine(device, raw));
}

void Engine::SetStations(const StationSnapshot &stations) {
  std::map<std::string, std::pair<V3, M3>> raw;
  std::map<std::string, int> channels;
  for (const StationPose &s : stations.stations) {
    raw[s.serial] = {s.p, s.R};
    if (s.generation == Generation::V2 && s.channel > 0) channels[s.serial] = s.channel;
  }
  std::string text = impl_->Recording() ? StationsLine(stations) : std::string();
  impl_->core->SetStationsRaw(raw, stations.held);
  impl_->core->SetChannels(channels);
  impl_->core->SetSourceInfo(StationOriginName(stations.origin), stations.room, stations.settled, stations.epoch);
  bool changed;
  {
    std::lock_guard<std::mutex> g(impl_->snap_m);
    impl_->snapshot = stations;
    changed = text != impl_->snapshot_text;
    if (changed) impl_->snapshot_text = text;
  }
  if (changed && !text.empty()) impl_->RecordState(impl_->now.load(), "stations", text);
}

void Engine::SetStreamer(const std::string &id) { impl_->core->SetStreamer(id); }

bool Engine::GravityFrame(M3 &C, M3 &turn, std::string &key) { return impl_->core->GravityFrame(C, turn, key); }

void Engine::SetGravity(bool on, const M3 &tilt) {
  if (impl_->Recording()) impl_->RecordState(impl_->now.load(), "gravity", GravityCommandLine(on, tilt));
  impl_->gravity = on;
  impl_->core->SetGravity(on, tilt);
}

Transform Engine::Tick(double now) {
  impl_->Seen(now);
  if (impl_->Recording()) impl_->Record(now, TickLine(now));
  Transform x = impl_->core->Tick(now);
  std::lock_guard<std::mutex> g(impl_->st_m);
  impl_->last_xf = x;
  return x;
}

void Engine::SetPaused(bool paused) {
  if (impl_->Recording()) impl_->RecordState(impl_->now.load(), "pause", PauseCommandLine(paused));
  impl_->paused = paused;
  impl_->core->SetPaused(paused);
}

void Engine::Realign() {
  if (impl_->Recording()) impl_->Record(impl_->now.load(), RealignCommandLine());
  impl_->core->Realign();
}

void Engine::ResetRoom() {
  if (impl_->Recording()) impl_->Record(impl_->now.load(), ResetRoomCommandLine());
  impl_->core->ResetRoom();
}

EngineStatus Engine::GetStatus(double now) {
  EngineCore::Status st = impl_->core->GetStatus(now);
  EngineStatus s;
  StationSnapshot snap;
  {
    std::lock_guard<std::mutex> g(impl_->snap_m);
    snap = impl_->snapshot;
  }
  CameraRig rig;
  RigTraits traits;
  if (impl_->core->Rig(rig, traits))
    for (int i = 0; i < kMaxCam; i++) s.cameras_used += rig.Used(i);
  s.camera_fps = st.cam_fps;
  s.spots_per_s = st.spot_rate;
  s.sightings_per_s = st.sight_rate;
  double lf = impl_->last_frame.load();
  s.frame_age_s = lf < 0 ? -1 : std::max(0.0, now - lf);
  s.rtt_ms = st.rtt * 1000;
  s.head = st.head_still == 2 ? HeadMotion::Frozen : st.head_still == 1 ? HeadMotion::Still : HeadMotion::Moving;

  s.origin = snap.origin;
  s.settled = snap.settled;
  s.stations_listed = (int)snap.stations.size();
  s.stations_placing = snap.placing;
  V3 head;
  bool has_head = impl_->core->poses().Latest(head);
  Transform xf;
  {
    std::lock_guard<std::mutex> g(impl_->st_m);
    xf = impl_->last_xf;
  }
  {
    std::lock_guard<std::mutex> g(impl_->body_m);
    M3 R = ToM3(xf.q);
    for (auto &kv : impl_->bodies) {
      if (now - kv.second.t > kTrackedAge) continue;
      s.tracked_devices++;
      if (has_head && xf.active && norm(R * kv.second.raw + xf.t - head) <= kNearHead) s.worn_near_head++;
    }
  }
  for (const EngineCore::Status::St &e : st.st) {
    StationStatus ss;
    ss.serial = e.serial;
    for (const StationPose &p : snap.stations)
      if (p.serial == e.serial) {
        ss.generation = p.generation;
        ss.channel = p.channel;
      }
    ss.support = e.support;
    ss.seen_s = e.last_seen;
    ss.distance_m = e.dist;
    s.stations.push_back(ss);
  }

  s.has = st.has_x;
  s.locked = st.locked;
  s.paused = impl_->paused;
  s.yaw_deg = st.x[0] * kDeg;
  s.t = V3{st.x[1], st.x[2], st.x[3]};
  s.median_deg = st.has_x ? st.med : -1;
  s.sightings = st.n;
  s.settling_cm = st.lag_cm;
  s.pose_delay_ms = st.pose_delay * 1000;
  s.delay_learned = st.timing_learned;

  int readings = 0;
  double tilt = 0;
  impl_->core->Level(readings, tilt);
  s.level_source = impl_->gravity ? LevelSource::Imu : readings > 0 ? LevelSource::Cameras : LevelSource::None;
  s.tilt_deg = tilt;

  {
    std::lock_guard<std::mutex> g(impl_->st_m);
    if (!impl_->status_seen) {
      impl_->status_seen = true;
      impl_->lock_change = impl_->head_change = now;
      impl_->was_locked = s.locked;
      impl_->head = s.head;
    }
    if (s.locked != impl_->was_locked) {
      impl_->was_locked = s.locked;
      impl_->lock_change = now;
    }
    if (s.head != impl_->head) {
      impl_->head = s.head;
      impl_->head_change = now;
    }
    s.since_s = s.locked && st.locked_for >= 0 ? st.locked_for : now - impl_->lock_change;
    s.head_s = now - impl_->head_change;
  }

  if (s.paused) s.state = EngineState::Paused;
  else if (s.frame_age_s < 0 || s.frame_age_s > kCameraTimeout) s.state = EngineState::NoCameras;
  else if (s.stations_listed + s.stations_placing < 2) s.state = EngineState::NoStations;
  else if (!s.settled) s.state = EngineState::Settling;
  else if (s.locked) s.state = EngineState::Aligned;
  else s.state = EngineState::Acquiring;
  return s;
}

void Engine::SetDigest(FILE *f) { impl_->core->SetDigest(f); }

bool Engine::WillStep(double now) const { return impl_->core->WillStep(now); }

void Engine::ForcePoseDelay(double s) { impl_->core->ForcePoseDelay(s); }

std::string Engine::SpotSummary() {
  std::vector<Field> f;
  EngineCore::SpotFields({}, impl_->core->spots(), f);
  return FormatEvent({impl_->now.load(), "spots.total", f});
}

// ---------------------------------------------------------------- EngineCore

// A new pose delay: the recent sightings are placed again with it (PoseTiming records); the next fit and estimate use
// the new value.
void EngineCore::Retime(double old_e, double new_e) {
  const auto &rec = timing_.recs();
  if (rec.empty()) return;
  std::vector<double> T, G;
  std::vector<V3> O, D;
  std::vector<int> C;
  std::vector<char> B;
  std::vector<float> A;
  for (auto &r : rec) {
    double t = r.tg - new_e, w;
    M3 R;
    V3 p;
    if (!poses_.At(t, R, p) || !poses_.Speed(t, w) || poses_.Still(t) || w > kWmax) continue;
    T.push_back(t);
    O.push_back(p + R * r.od);
    D.push_back(R * r.dd);
    G.push_back(r.hg);
    C.push_back(r.cam);
    B.push_back(r.bright);
    A.push_back(r.sr);
  }
  solver_.Replace(rec.front().tg - old_e, T, O, D, G, C, B, A);
}

static std::string Join(const std::string &dir, const char *name) {
  if (dir.empty()) return "";  // no data folder: no file
  char e = dir.back();
  return dir + ((e == '\\' || e == '/') ? "" : "/") + name;
}

static RoomFile LoadRoom(const std::string &dir, RoomFile::LoadResult &result, int &line) {
  RoomFile f;
  result = f.Load(Join(dir, "room.json"), &line);
  return f;
}

void EngineCore::SaveRoom() {
  sfile_.origin = origin_;
  sfile_.room = room_id_;
  sfile_.Save(Join(cfg_.dir, "room.json"));
}

void EngineCore::FrameChanged(const ReferenceFrame::Change &c) {
  if (c.kind == ReferenceFrame::Change::kLeftOut)
    emit_("room.station_left_out", {FStr("station", c.station), FNum("off_cm", c.off_m * 100, 0)});
  else
    emit_("room.frame_turned", {FNum("turn_deg", c.deg, 2), FBool("within_limit", c.ok)});
}

EngineCore::EngineCore(CoreConfig cfg, EmitFn emit)
    : cfg_(std::move(cfg)), emit_(std::move(emit)), sfile_(LoadRoom(cfg_.dir, room_load_, room_line_)),
      frame_(sfile_, [this](const ReferenceFrame::Change &c) { FrameChanged(c); }),

      solver_(emit_, 1, std::map<std::string, V3>()) {
  if (cfg_.arrival_clock) pose_delay_ = kPoseDelayArrival;
  EngineProbe::Register(this);
  solver_.SetBody([this](const X4 &x) { return BodyDist(x); });
  solver_.SetMotion([this](const X4 &x, double &moved) { return BodyMotion(x, moved); });
  solver_.SetInImage([this](int cam, V3 d) {
    std::lock_guard<std::mutex> g(net_);
    return have_optics_ && rig_.InImage(cam, d, 8.0);
  });
  if (room_load_ == RoomFile::LoadResult::Invalid)
    emit_("file.invalid", {FStr("path", "room.json"), FInt("line", room_line_)});
  if (sfile_.loaded)
    emit_("room.loaded", {FStr("anchor", sfile_.anchor), FInt("layout_stations", frame_.layout() ? (int)sfile_.ref.size() : 0)});
  else
    emit_("room.absent", {});
  if (cfg_.per_headset) {
    seeded_ = true;  // the headset's state.json is read once the headset is known (ApplyHeadset)
  } else {
    state_path_ = Join(cfg_.dir, "state.json");
    state_name_ = "state.json";
    LoadState();
  }
  // A place kept by earlier sessions starts this session widened by kPlaceAge.
  for (auto &kv : sfile_.place) {
    RoomFile::Place p = kv.second;
    p.sd_d = std::hypot(p.sd_d, kPlaceAge);
    p.sd_h = std::hypot(p.sd_h, kPlaceAge);
    place_prior_[kv.first] = p;
  }
}

EngineCore::~EngineCore() { EngineProbe::Unregister(this); }

// 4-DOF fit of the reference frame to headset space from the stations with a saved position.
bool EngineCore::Seed(const std::map<std::string, V3> &raw, X4 &x, double &miss) {
  std::vector<V3> S, Q;
  for (auto &kv : raw) {
    auto it = saved_stations_.find(kv.first);
    if (it != saved_stations_.end()) { S.push_back(kv.second); Q.push_back(it->second); }
  }
  if (S.size() < 2) return false;
  x = YawFit(S, Q);
  V3 t{x[1], x[2], x[3]};
  miss = 0;
  for (size_t i = 0; i < S.size(); i++) miss = std::max(miss, norm(Ry(x[0]) * S[i] + t - Q[i]));
  return true;
}

// Drops the sightings, the fit and the applied transform; lighthouse devices stay uncorrected until the next lock.
void EngineCore::ClearAlignment() {
  solver_.Clear();
  {
    std::lock_guard<std::mutex> g(st_m_);
    last_st_ = StepStat();
  }
  have_applied_ = false;
  applied_ = X4{};
  lock_time_ = -1;
  resets_seen_ = solver_.resets();
  sum_t_ = -1;
  sum_n_ = 0;
}

void EngineCore::Realign() {
  bool had = solver_.has_x();
  X4 x = solver_.x();
  ClearAlignment();
  if (had) solver_.Refuse(x, last_step_ + kRefuseTime);
  saved_stations_.clear();
  seeded_ = true;
  SaveState(X4{}, {}, true);
  emit_("engine.realign", {FBool("had_alignment", had), FNum("refuse_near_m", kRefuseNear, 1),
                           FNum("refuse_s", had ? kRefuseTime : 0.0, 0)});
}

void EngineCore::ResetRoom() {
  Realign();
  {
    solver_.DropStations();
    sfile_ = RoomFile();
    frame_.Reset();
    steady_.clear();
    own_.clear();
    turn_said_ = M3();
    std::remove(Join(cfg_.dir, "room.json").c_str());
    place_prior_.clear();
    place_sess_.clear();
    place_off_.clear();
    left_seen_.clear();
    left_since_ = 0;
    bad_since_ = tilt_since_ = -1;
    place_saved_ = -1e18;
  }
  emit_("engine.reset_room", {});
}

// The source has another room: its lighthouse space has nothing to do with the one before. Beside the room, drops what
// was measured in that space: the alignment Realign refuses, the lighthouse devices' places and the gravity level.
void EngineCore::LeaveRoom() {
  ResetRoom();
  solver_.DropRefusal();
  frame_resets_++;
  std::lock_guard<std::mutex> g(body_m_);
  body_.clear();
}

void EngineCore::DigestFrame() {
  Fnv64 h;
  {
    std::lock_guard<std::mutex> g(net_);
    h.Int(fd_.cam).Num(fd_.hs).Int(fd_.grid_lag).Num(fd_.lag).Int(fd_.have_lag).Num(fd_.period);
    h.Int(fd_.mapped).Num(fd_.mapped ? fd_.grid_pc : 0.0);
    h.Int(spots_.frames).Int(spots_.seen).Int(spots_.used).Int(spots_.still).Int(spots_.fast).Int(spots_.big);
    h.Int(spots_.other).Int(spots_.dim).Int((int64_t)waiting_.size());
  }
  h.Int((int64_t)solver_.rays());
  fprintf(digest_, "F %ld %016llx\n", ++digest_frames_, (unsigned long long)h.value());
}

void EngineCore::DigestTick(double now, const Transform &out) {
  Fnv64 h;
  h.Num(now).Int(solver_.has_x());
  X4 x = solver_.x();
  for (int i = 0; i < 4; i++) h.Num(x[i]);
  h.Int(solver_.resets()).Num(pose_delay_).Int(locked_).Int(lock_time_ >= 0).Num(lock_time_);
  h.Int(have_applied_);
  for (int i = 0; i < 4; i++) h.Num(applied_[i]);
  h.Int(out.active).Num(out.q.w).Num(out.q.x).Num(out.q.y).Num(out.q.z).Num(out.t.x).Num(out.t.y).Num(out.t.z);
  M3 C;
  V3 tc;
  frame_.Rotation(C, tc);
  for (int i = 0; i < 3; i++)
    for (int j = 0; j < 3; j++) h.Num(C.m[i][j]);
  h.Num(tc.x).Num(tc.y).Num(tc.z).Int(frame_.ok());
  for (int i = 0; i < 3; i++)
    for (int j = 0; j < 3; j++) h.Num(sfile_.level.m[i][j]);
  h.Int(sfile_.level_n).Int(sfile_.loaded).Str(sfile_.anchor).Num(sfile_.anchor_p.x).Num(sfile_.anchor_p.y);
  h.Num(sfile_.anchor_p.z).Int((int64_t)sfile_.ref.size()).Int((int64_t)sfile_.place.size());
  StepStat st;
  {
    std::lock_guard<std::mutex> g(st_m_);
    st = last_st_;
  }
  h.Int(st.n).Int(st.has_med).Num(st.has_med ? st.med : 0.0).Int(st.cond).Int(st.jump).Int(st.has_per);
  for (auto &kv : st.per) h.Str(kv.first).Int(kv.second);
  {
    std::vector<std::string> keys;
    std::vector<V3> S, Z;
    solver_.Stations(keys, S, Z);
    for (size_t i = 0; i < keys.size(); i++) h.Str(keys[i]).Num(S[i].x).Num(S[i].y).Num(S[i].z);
  }
  {
    std::lock_guard<std::mutex> g(net_);
    h.Int(spots_.frames).Int(spots_.seen).Int(spots_.used).Int(spots_.still).Int(spots_.fast).Int(spots_.big);
    h.Int(spots_.other).Int(spots_.dim);
  }
  h.Int((int64_t)solver_.rays()).Num(solver_.dot_size()).Int(solver_.starved());
  fprintf(digest_, "T %lld %016llx\n", (long long)(now * 1e9), (unsigned long long)h.value());
}

void EngineCore::SpotFields(const Spots &a, const Spots &b, std::vector<Field> &f) {
  f.push_back(FInt("frames", b.frames - a.frames));
  f.push_back(FInt("spots", b.seen - a.seen));
  f.push_back(FInt("used", b.used - a.used));
  f.push_back(FInt("head_still", b.still - a.still));
  f.push_back(FInt("head_fast", b.fast - a.fast));
  f.push_back(FInt("large", b.big - a.big));
  f.push_back(FInt("no_pose", b.other - a.other));
  f.push_back(FInt("dim", b.dim - a.dim));
  f.push_back(FInt("unsettled", b.unsettled - a.unsettled));
}

// The frame the gravity filter levels, with any number of stations.
bool EngineCore::GravityFrame(M3 &C, M3 &turn, std::string &key) {
  if (!sfile_.loaded || frame_.ok() != 1) return false;
  C = frame_.Turn();
  V3 t;
  frame_.Rotation(turn, t);
  turn = turn * T(C);
  Quat q = ToQuat(sfile_.anchor_R);
  key = Fmt("%s %.5f %.5f %.5f %.5f %d", sfile_.anchor.c_str(), q.w, q.x, q.y, q.z, frame_resets_);
  return true;
}

// The camera level.
void EngineCore::LevelStep(const std::map<std::string, std::pair<V3, M3>> &raw, double now) {
  if (gravity_on_) return;  // the gravity filter's level is applied
  if (!sfile_.loaded || frame_.ok() != 1 || !solver_.has_x() || now - lock_time_ < kLevelSettle) return;
  if (!(BodyDist(solver_.x()) < kLevelBody)) return;
  Solver::LevelR lv;
  if (!solver_.Level(sfile_.anchor_p, lv)) return;
  if (lv.sd * kDeg > kLevelSd) return;  // the time slices disagree
  double step = RotDeg(lv.tilt);
  if (RotDeg(lv.tilt * sfile_.level) > (frame_.room() ? kLevelMaxHeld : kMaxRot)) return;  // over the limit of a level
  bool moved = sfile_.level_n > 0 && step > kLevelJump;
  if (moved && (!level_far_ || RotDeg(lv.tilt * T(level_far_tilt_)) > kLevelJump / 2)) {
    level_far_ = true;  // the next reading decides
    level_far_tilt_ = lv.tilt;
    return;
  }
  level_far_ = false;
  if (!moved && sfile_.level_n > 0 && now - level_read_ < kLevelEvery) return;  // a restart is taken at once
  level_read_ = now;
  int n = moved ? 0 : std::min(sfile_.level_n, kLevelMemory - 1);
  double share = 1.0 / (n + 1);
  Quat q = ToQuat(lv.tilt);  // the reading's share of its turn, about the same axis
  double half = std::atan2(std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z), q.w), s = std::sin(half * share);
  double k = half > 1e-12 ? s / std::sin(half) : share;
  M3 part = ToM3(Quat{std::cos(half * share), q.x * k, q.y * k, q.z * k});
  M3 L = part * sfile_.level;
  sfile_.level = L;
  sfile_.level_n = n + 1;
  SaveRoom();
  frame_.Update(raw);
  for (auto &kv : placed_) {
    V3 p; M3 R;
    frame_.Apply(kv.second.first, kv.second.second, p, R);
    solver_.SetStation(kv.first, p, R);
  }
  X4 x = solver_.x();  // the alignment moved toward the reading's by the same share
  x[0] += share * Wrap(lv.x[0] - x[0]);
  for (int i = 1; i < 4; i++) x[i] += share * (lv.x[i] - x[i]);
  solver_.Relevel(x);
  emit_("level.step", {FNum("step_deg", step * share, 3), FNum("reading_deg", step, 3), FInt("readings", sfile_.level_n),
                       FBool("restarted", moved), FNum("level_deg", RotDeg(L), 2), FInt("stations", lv.stations),
                       FNum("median_deg", lv.med, 3)});
}

// A fitted frame takes its stations' poses once three are listed (ReferenceFrame::Layout follows them) and adds new
// ones as they come.
void EngineCore::LayoutStep(const std::map<std::string, std::pair<V3, M3>> &raw, double now) {
  if (!sfile_.loaded || frame_.ok() != 1) return;
  bool was = frame_.layout();
  if (!was && raw.size() < 3) return;
  if (!was || frame_.miss() <= kMoved) bad_since_ = -1;
  else if (bad_since_ < 0) bad_since_ = now;
  double tilt = TiltDeg(frame_.Anchored());
  if (!was || tilt <= kMaxRot) tilt_since_ = -1;
  else if (tilt_since_ < 0) tilt_since_ = now;
  std::string left = frame_.left();
  if (left != left_seen_) { left_seen_ = left; left_since_ = now; }
  std::vector<Field> why;
  if (bad_since_ >= 0 && now - bad_since_ >= kLayoutMoved)
    why = {FStr("reason", "stations_moved"), FNum("miss_cm", frame_.miss() * 100, 0)};
  else if (was && !left.empty() && now - left_since_ >= kLayoutMoved)
    why = {FStr("reason", "station_moved"), FStr("station", left)};
  else if (tilt_since_ >= 0 && now - tilt_since_ >= kLayoutMoved)
    why = {FStr("reason", "tilted"), FNum("tilt_deg", tilt, 1)};
  if (!why.empty() && raw.size() >= 3) {
    sfile_.ref.clear();
    sfile_.ref.insert(raw.begin(), raw.end());
    sfile_.level = M3();  // lighthouse space as it is now; the level is found again
    sfile_.level_n = 0;
    SaveRoom();
    bad_since_ = tilt_since_ = -1;
    left_since_ = now;
    solver_.DropHeights();
    frame_resets_++;
    emit_("room.reset", why);
    frame_.Update(raw);
    return;
  }
  int n = 0;
  for (auto &kv : raw) {
    if (sfile_.ref.count(kv.first)) continue;
    V3 p; M3 R;
    frame_.Unlevelled(kv.second.first, kv.second.second, p, R);
    sfile_.ref[kv.first] = {p, R};
    n++;
    if (was) emit_("room.station_added", {FStr("station", kv.first)});
  }
  if (!n) return;
  if (!was) emit_("room.layout_started", {FInt("stations", n)});
  SaveRoom();
  frame_.Update(raw);
}

// The part the changes share, per axis: their median. Of two middle values the smaller, 0 when their signs differ.
static V3 Shared(const std::vector<V3> &v) {
  V3 out;
  for (int a = 0; a < 3; a++) {
    std::vector<double> c;
    for (const V3 &x : v) c.push_back(x[a]);
    std::sort(c.begin(), c.end());
    const double lo = c[(c.size() - 1) / 2], hi = c[c.size() / 2];
    out[a] = lo * hi <= 0 ? 0 : std::fabs(lo) < std::fabs(hi) ? lo : hi;
  }
  return out;
}

// openhouse levels a held room for minutes, by thousandths of a degree per second. The frame follows the change all
// stations share against their places (RoomFile::ref); the rest is a station's own. false: fewer than two stations.
bool EngineCore::FollowRoom(const std::map<std::string, std::pair<V3, M3>> &raw) {
  struct Known { V3 p, ref; };
  std::vector<Known> at;
  std::vector<V3> turns, shifts;
  for (auto &kv : raw) {
    auto r = sfile_.ref.find(kv.first);
    if (r == sfile_.ref.end()) continue;
    V3 p; M3 R;
    frame_.Unlevelled(kv.second.first, kv.second.second, p, R);
    at.push_back({p, r->second.first});
    turns.push_back(RotVec(r->second.second * T(R)));
  }
  if (at.size() < 2 || !frame_.layout()) return false;
  const M3 turn = FromRotVec(Shared(turns));
  const V3 about = at[0].p;
  for (const Known &k : at) shifts.push_back(k.ref - (about + turn * (k.p - about)));
  frame_.Move(turn, about, Shared(shifts));
  if (RotDeg(frame_.Turn() * T(turn_said_)) >= kRoomSayTurn) {
    turn_said_ = frame_.Turn();
    emit_("room.map_moved", {FNum("turn_deg", RotDeg(turn_said_), 2)});
  }
  return true;
}

// A held room: the lighthouse driver keeps the stations fixed; a station's place changes when the source places it
// again.
void EngineCore::RoomStep(const std::map<std::string, std::pair<V3, M3>> &raw, double now) {
  if (!sfile_.loaded || frame_.ok() != 1) return;
  const bool told = FollowRoom(raw);
  int added = 0;
  for (auto &kv : raw) {
    V3 p; M3 R;
    frame_.Unlevelled(kv.second.first, kv.second.second, p, R);
    auto r = sfile_.ref.find(kv.first);
    if (r == sfile_.ref.end()) {
      added++;
      room_said_[kv.first] = p;
      emit_("room.map_station_added", {FStr("station", kv.first)});
      sfile_.ref[kv.first] = {p, R};
      continue;
    }
    auto said = room_said_.emplace(kv.first, r->second.first).first;
    double d = norm(p - said->second);
    if (d >= kRoomSay) {
      emit_("room.map_station_moved", {FStr("station", kv.first), FNum("moved_mm", d * 1000, 1)});
      said->second = p;
    }
    if (!told) continue;
    Own &o = own_[kv.first];
    o.n = std::min(o.n + 1, kOwnSteps);
    o.p += (p - r->second.first - o.p) * (1 / o.n);
    o.turn += (RotVec(R * T(r->second.second)) - o.turn) * (1 / o.n);
    const bool far = norm(p - r->second.first) >= kEpochMoved;
    if (far || (o.n == kOwnSteps && (norm(o.p) > kOwnMoved || norm(o.turn) * kDeg > kOwnTurned))) {
      r->second = {p, R};
      o = Own();
      room_dirty_ = true;
    }
  }
  if (added || (room_dirty_ && now - room_saved_ >= kRoomSaveEvery)) {
    room_saved_ = now;
    room_dirty_ = false;
    SaveRoom();
  }
  if (added) frame_.Update(raw);
}

// A fitted frame with the anchor and one other station listed (three or more: the layout fit places them).
bool EngineCore::TwoStations(const std::map<std::string, std::pair<V3, M3>> &raw, std::string &other) const {
  if (!sfile_.loaded || frame_.layout() || frame_.ok() != 1 || raw.size() != 2 || !raw.count(sfile_.anchor))
    return false;
  for (auto &kv : raw)
    if (kv.first != sfile_.anchor) other = kv.first;
  return true;
}

// true when two measurements of a station's place are too far apart to be of one place.
static bool Apart(double a, double sd_a, double b, double sd_b) {
  return std::fabs(a - b) > kPlaceMoved && std::fabs(a - b) > kPlaceSigmas * std::hypot(sd_a, sd_b);
}

// The second station of a two-station fitted room where the cameras see it from the anchor (Tick passes it to the
// solver).
void EngineCore::PlaceStep(const std::map<std::string, std::pair<V3, M3>> &raw, double now) {
  std::string other;
  if (!TwoStations(raw, other)) return;
  std::map<std::string, Solver::Seen> seen;
  if (!solver_.Triangulate(seen) || !seen.count(sfile_.anchor) || !seen.count(other)) return;
  const Solver::Seen &a = seen[sfile_.anchor], &b = seen[other];
  V3 v = b.q - a.q;
  double d = std::hypot(v.x, v.z);
  if (d < kApartMin) return;
  V3 hv{v.x / d, 0, v.z / d};
  M3 C;
  for (int i = 0; i < 3; i++)
    for (int j = 0; j < 3; j++) C.m[i][j] = a.C.m[i][j] + b.C.m[i][j];
  double sd_d = std::sqrt(std::max(0.0, dot(hv, C * hv))), sd_h = std::sqrt(std::max(0.0, C.m[1][1]));
  emit_("place.reading", {FStr("station", other), FNum("d_m", d, 4), FNum("h_m", v.y, 4), FNum("sd_d_m", sd_d, 4),
                          FNum("sd_h_m", sd_h, 4), FInt("anchor_cells", a.cells), FInt("station_cells", b.cells)});
  if (a.cells < kPlaceCells || b.cells < kPlaceCells || sd_d > kPlaceSdD || sd_h > kPlaceSdH) return;
  auto info = [](const PlaceM &p) { return 1 / (p.sd_d * p.sd_d) + 1 / (p.sd_h * p.sd_h); };
  auto &L = place_sess_[other];
  PlaceM m{std::min(a.t0, b.t0), now, d, v.y, sd_d, sd_h};
  if (!L.empty() && (Apart(m.d, m.sd_d, L.back().d, L.back().sd_d) || Apart(m.h, m.sd_h, L.back().h, L.back().sd_h)))
    L.clear();  // the station moved
  if (!L.empty() && m.t0 < L.back().t1) {
    if (info(m) > info(L.back())) L.back() = m;
  } else {
    L.push_back(m);
  }
  double wd = 0, wh = 0, md = 0, mh = 0;
  for (const PlaceM &p : L) {
    wd += 1 / (p.sd_d * p.sd_d); md += p.d / (p.sd_d * p.sd_d);
    wh += 1 / (p.sd_h * p.sd_h); mh += p.h / (p.sd_h * p.sd_h);
  }
  RoomFile::Place s{md / wd, mh / wh, std::max(kPlaceSessD, 1 / std::sqrt(wd)),
                        std::max(kPlaceSessH, 1 / std::sqrt(wh))}, use = s;
  auto pr = place_prior_.find(other);
  if (pr != place_prior_.end()) {
    const RoomFile::Place &p = pr->second;
    double gd = s.d - p.d, gh = s.h - p.h;
    bool off = Apart(s.d, s.sd_d, p.d, p.sd_d) || Apart(s.h, s.sd_h, p.h, p.sd_h);
    int &n = place_off_[other];
    n = off ? n + 1 : 0;
    if (n >= 3) {
      emit_("place.moved", {FStr("station", other), FStr("anchor", sfile_.anchor), FNum("d_cm", gd * 100, 1),
                            FNum("h_cm", gh * 100, 1)});
      place_prior_.erase(pr);
      n = 0;
    } else if (off) {
      return;  // the kept place stays
    } else {
      double pd = 1 / (p.sd_d * p.sd_d), ps = 1 / (s.sd_d * s.sd_d), qd = 1 / (p.sd_h * p.sd_h), qs = 1 / (s.sd_h * s.sd_h);
      use = {(p.d * pd + s.d * ps) / (pd + ps), (p.h * qd + s.h * qs) / (qd + qs), 1 / std::sqrt(pd + ps),
             1 / std::sqrt(qd + qs)};
    }
  }
  use.sd_d = std::max(use.sd_d, kPlaceFloor);
  use.sd_h = std::max(use.sd_h, kPlaceFloor);
  auto it = sfile_.place.find(other);
  bool had = it != sfile_.place.end() && it->second.sd_d <= kPlaceSdD && it->second.sd_h <= kPlaceSdH;
  double moved = it == sfile_.place.end() ? 1 : std::hypot(use.d - it->second.d, use.h - it->second.h);
  sfile_.place[other] = use;
  if (!had || moved >= kPlaceSay) {
    V3 pa, pb;
    M3 R;
    frame_.Apply(raw.at(sfile_.anchor).first, raw.at(sfile_.anchor).second, pa, R);
    frame_.Apply(raw.at(other).first, raw.at(other).second, pb, R);
    V3 w = pb - pa;
    emit_("place.measured", {FStr("station", other), FStr("anchor", sfile_.anchor), FNum("d_m", use.d, 3),
                             FNum("h_cm", use.h * 100, 1), FNum("sd_d_cm", use.sd_d * 100, 1),
                             FNum("sd_h_cm", use.sd_h * 100, 1), FNum("runtime_d_m", std::hypot(w.x, w.z), 3),
                             FNum("runtime_h_cm", w.y * 100, 1)});
  }
  if (moved > kPlaceSaveMoved && (!had || now - place_saved_ >= kPlaceSaveEvery)) {
    place_saved_ = now;
    SaveRoom();
  }
}

void EngineCore::LevelCheck(double /*now*/) {
  std::vector<std::string> keys;
  std::vector<V3> S, Z;
  solver_.Stations(keys, S, Z);
  if (S.size() != 2) return;  // three or more stations: LevelStep levels with the cameras
  // A measured station stays where the cameras put it; no check.
  if (solver_.measured(keys[0]) || solver_.measured(keys[1])) return;
  V3 b = S[1] - S[0];
  double h = std::hypot(b.x, b.z);
  if (h < kApartMin) return;
  V3 axis{-b.z / h, 0, b.x / h}, pivot = (S[0] + S[1]) * 0.5;
  Solver::AxisR a;
  if (!solver_.LevelAxis(pivot, axis, a)) return;
  // The gravity tilt of the frame now about the same axis; the cameras' tilt before it is the sum.
  const M3 &G = frame_.gravity();
  V3 rg{G.m[2][1] - G.m[1][2], G.m[0][2] - G.m[2][0], G.m[1][0] - G.m[0][1]};
  double g = dot(rg, axis) * 0.5, cam = a.theta + g;
  emit_("level.axis", {FStr("station_a", keys[0]), FStr("station_b", keys[1]), FNum("camera_deg", cam * kDeg, 3),
                       FNum("sd_deg", a.sd * kDeg, 3), FNum("gravity_deg", g * kDeg, 3), FNum("median_deg", a.med, 3),
                       FBool("agree", !(std::fabs(a.theta) > kLevelAgreeSigmas * a.sd))});
}

// The stations as the solver gets them.
void EngineCore::SteadyStep(const std::map<std::string, std::pair<V3, M3>> &raw, bool room) {
  placed_ = raw;
  if (!room) {
    steady_.clear();
    return;
  }
  for (auto it = steady_.begin(); it != steady_.end();)
    it = raw.count(it->first) ? std::next(it) : steady_.erase(it);
  bool settled = settled_;
  for (auto &kv : placed_) {
    V3 p; M3 R;
    frame_.Unlevelled(kv.second.first, kv.second.second, p, R);
    auto it = steady_.find(kv.first);
    if (it == steady_.end()) {
      if (!settled) continue;
      steady_[kv.first] = {p, 1, 0};
      continue;
    }
    Steady &s = it->second;
    double off = norm(p - s.p);
    if (settled) s.off = off >= kSteadyMoved ? s.off + 1 : 0;
    bool far = settled && off >= kEpochMoved, held = settled && s.off >= kSteadyHeld;
    if (far || held) {
      emit_("room.steady_restart", {FStr("station", kv.first), FNum("off_mm", off * 1000, 1), FInt("steps", (int64_t)s.n),
                                    FInt("off_steps", s.off), FBool("sightings_dropped", far)});
      s = {p, 1, 0};
      if (far) solver_.StationsMoved(last_step_);
    } else if (settled) {
      s.n = std::min(s.n + 1, kSteadySteps);
      s.p += (p - s.p) * (1 / s.n);
    }
    kv.second.first = frame_.RawOf(s.p);
  }
}

// Two stations have 10 or more fitting sightings each.
static bool TwoFit(bool has_x, const StepStat &st) {
  if (!has_x || !st.has_per) return false;
  std::vector<int> c;
  for (auto &kv : st.per) c.push_back(kv.second);
  std::sort(c.begin(), c.end());
  return c.size() >= 2 && c[c.size() - 2] >= kLockInliers;
}

Transform EngineCore::Tick(double now) {
  Transform out = TickStep(now);
  if (digest_) DigestTick(now, out);
  return out;
}

// The headset space moved at t. Drops the records paired with head poses before it: the worn devices' places and the
// sightings of the pose delay estimate.
void EngineCore::DropBefore(double t) {
  {
    std::lock_guard<std::mutex> g(body_m_);
    while (!body_.empty() && body_.front().t < t) body_.pop_front();
  }
  std::lock_guard<std::mutex> g(net_);
  timing_.DropBefore(t + pose_delay_);
}

// A jump between two poses under kBrkJumpGap apart: the head stayed, the headset space moved by J = pose_b *
// pose_a'^-1, pose_a' the pose before the jump moved on to pose_b's time by its motion over the kJumpVelSpan before it.
bool EngineCore::CarryJump(const PoseBreak &pb) {
  Quat qa = pb.qa, q0;
  V3 pa = pb.pa, p0;
  double ta = pb.t - pb.gap_s;
  if (poses_.AtQ(ta - kJumpVelSpan, q0, p0)) {
    if (p0.x == pa.x && p0.y == pa.y && p0.z == pa.z && q0.w == qa.w && q0.x == qa.x && q0.y == qa.y && q0.z == qa.z)
      return false;
    double s = (pb.t - (ta - kJumpVelSpan)) / kJumpVelSpan;
    qa = Slerp(q0, pb.qa, s);
    pa = p0 + (pb.pa - p0) * s;
  }
  M3 K = ToM3(pb.qb) * T(ToM3(qa));
  double yaw = std::atan2(K.m[0][2] - K.m[2][0], K.m[0][0] + K.m[2][2]);
  V3 tj = pb.pb - Ry(yaw) * pa;
  solver_.Carry(pb.t, yaw, tj);
  DropBefore(pb.t);
  if (have_applied_) {
    V3 tt = Ry(yaw) * V3{applied_[1], applied_[2], applied_[3]} + tj;
    applied_ = X4{applied_[0] + yaw, tt.x, tt.y, tt.z};
  }
  emit_("head.pose_break", {FNum("gap_s", pb.gap_s, 2), FNum("jump_cm", pb.dist_m * 100, 0),
                            FNum("turn_deg", pb.deg, 1), FBool("carried", true), FNum("carried_yaw_deg", yaw * kDeg, 1)});
  return true;
}

Transform EngineCore::TickStep(double now) {
  ApplyHeadset();
  if (int src = hmd_src_; src != hmd_said_) {
    hmd_said_ = src;
    emit_("head.source", {FStr("source", src == 2 ? "headset_clock" : "host")});
  }
  if (int b = poses_.brk_id(); b != brk_seen_) {
    PoseBreak pb = poses_.last_break();
    if (pb.gap_s < kBrkJumpGap && CarryJump(pb)) brk_seen_ = b;
  }
  if (now - last_step_ >= kStepEvery) {
    last_step_ = now;
    bool broke = false;
    int b = poses_.brk_id();
    if (b != brk_seen_) {
      brk_seen_ = b;
      broke = true;
      PoseBreak pb = poses_.last_break();
      solver_.PoseBreak(pb.t);
      DropBefore(pb.t);
      emit_("head.pose_break", {FNum("gap_s", pb.gap_s, 2), FNum("jump_cm", pb.dist_m * 100, 0),
                                FNum("turn_deg", pb.deg, 1), FBool("carried", false)});
    }
    std::map<std::string, std::pair<V3, M3>> raw;
    std::map<std::string, int> chans;
    bool room;
    uint64_t epoch;
    {
      std::lock_guard<std::mutex> g(raw_m_);
      raw = raw_;
      chans = channels_;
      room = room_raw_;
      origin_ = origin_raw_;
      room_id_ = room_id_raw_;
      epoch = epoch_raw_;
    }
    // A new epoch of the station source: it placed a station again.
    if (have_epoch_ && epoch != epoch_) {
      double moved = 0;
      bool same = raw.size() == epoch_places_.size();
      for (auto &kv : raw) {
        auto it = epoch_places_.find(kv.first);
        if (it == epoch_places_.end()) same = false;
        else moved = std::max(moved, norm(kv.second.first - it->second));
      }
      bool drop = !same || moved >= kEpochMoved;
      if (drop) solver_.StationsMoved(now);
      std::vector<Field> f{FInt("epoch", (int64_t)epoch)};
      if (same) f.push_back(FNum("moved_mm", moved * 1000, 1));
      f.push_back(FBool("sightings_dropped", drop));
      emit_("station.epoch", f);
    }
    if (!have_epoch_ || epoch != epoch_) {
      epoch_places_.clear();
      for (auto &kv : raw) epoch_places_[kv.first] = kv.second.first;
    }
    epoch_ = epoch;
    have_epoch_ = true;
    if (sfile_.loaded && !sfile_.room.empty() && !room_id_.empty() && sfile_.room != room_id_) {
      emit_("room.changed", {FStr("room", room_id_), FStr("room_file", sfile_.room)});
      LeaveRoom();
    }
    for (auto &kv : chans) solver_.SetChannel(kv.first, kv.second);
    if (!sfile_.loaded && !raw.empty()) {  // first run: the reference frame is pinned to the station nearest the origin
      auto best = raw.begin();
      for (auto it = raw.begin(); it != raw.end(); ++it)
        if (norm(it->second.first) < norm(best->second.first)) best = it;
      sfile_.loaded = true;
      sfile_.anchor = best->first;
      sfile_.anchor_p = best->second.first;
      sfile_.anchor_R = best->second.second;
      SaveRoom();
      emit_("room.anchor_set", {FStr("anchor", best->first)});
    } else if (sfile_.loaded && !frame_.layout() && raw.count(sfile_.anchor)) {  // follows a moved anchor
      auto &a = raw[sfile_.anchor];
      if (RotDeg(sfile_.anchor_R * T(a.second)) > kMaxRot || norm(a.first - sfile_.anchor_p) > kMoved) {
        sfile_.anchor_p = a.first;
        sfile_.anchor_R = a.second;
        sfile_.level = M3();  // lighthouse space as it is now; the level is found again
        sfile_.level_n = 0;
        SaveRoom();
        solver_.DropHeights();
        emit_("room.anchor_moved", {FStr("anchor", sfile_.anchor)});
      }
    }
    room = room && sfile_.loaded;
    if (room != frame_.room())
      emit_("room.mode", {FStr("mode", room ? "held" : "fitted")});
    frame_.SetRoom(room);
    frame_.Update(raw);
    if (room) RoomStep(raw, now);
    else LayoutStep(raw, now);
    SteadyStep(raw, room);
    if (sfile_.loaded) {  // two stations: the second at the cameras' place, in the source's direction from the anchor
      std::string other;
      bool two = TwoStations(raw, other);
      for (auto &kv : sfile_.place) {
        const RoomFile::Place &pl = kv.second;
        auto it = raw.find(kv.first);
        if (!two || kv.first != other || it == raw.end() || pl.sd_d > kPlaceSdD || pl.sd_h > kPlaceSdH) {
          solver_.DropFix(kv.first);
          continue;
        }
        const auto &an = raw.at(sfile_.anchor);
        V3 pa, pb;
        M3 R;
        frame_.Apply(an.first, an.second, pa, R);
        frame_.Apply(it->second.first, it->second.second, pb, R);
        V3 v = pb - pa;
        double h = std::hypot(v.x, v.z);
        if (h < kApartMin) solver_.DropFix(kv.first);
        else solver_.SetFix(kv.first, pa + V3{v.x / h * pl.d, pl.h, v.z / h * pl.d});
      }
    }
    std::map<std::string, V3> cs;
    for (auto &kv : placed_) {
      V3 p; M3 R;
      frame_.Apply(kv.second.first, kv.second.second, p, R);
      solver_.SetStation(kv.first, p, R);
    }
    {
      std::vector<std::string> keys;
      std::vector<V3> S, Z;
      solver_.Stations(keys, S, Z);
      for (size_t i = 0; i < keys.size(); i++)
        if (raw.count(keys[i])) cs[keys[i]] = S[i];
    }
    if (!seeded_ && cs.size() >= 2) {
      seeded_ = true;
      X4 x;
      double miss;
      bool fit = Seed(cs, x, miss);
      if (fit && miss < kSeedMiss) {
        solver_.Reset(x);
        emit_("align.seeded", {FNum("yaw_deg", x[0] * kDeg, 3), FNum("tx_m", x[1], 4), FNum("ty_m", x[2], 4),
                               FNum("tz_m", x[3], 4), FNum("miss_cm", miss * 100, 1)});
      } else if (fit) {
        emit_("align.seed_rejected", {FNum("miss_cm", miss * 100, 1), FNum("limit_cm", kSeedMiss * 100, 1)});
      } else {
        emit_("align.seed_rejected", {FStr("reason", "fewer_than_2_saved")});
      }
    }
    if (have_applied_) solver_.SetShown(applied_);
    StepStat st = solver_.Step(now);
    bool reset = solver_.resets() != resets_seen_;
    if (reset) { resets_seen_ = solver_.resets(); lock_time_ = now; }
    // Locked: two stations have 10 fitting sightings.
    {
      int best = 0;
      for (auto &kv : st.per) best = std::max(best, kv.second);
      locked_ = TwoFit(solver_.has_x(), st) ||
                (locked_ && !broke && !reset && !st.jump && solver_.has_x() && st.has_per && best >= kLockInliers);
    }
    {
      std::lock_guard<std::mutex> g(st_m_);
      last_st_ = st;
    }
    // Locked: align.station_fit and align.fit_report every 300 s and when the lock ends.
    auto fit_line = [&](const char *what) {
      auto meter = solver_.TakeMeter();
      std::vector<double> all_s, all_a;
      for (auto &kv : st.per) {
        auto m = st.per_med.find(kv.first);
        auto w = fit_worst_.find(kv.first);
        std::vector<Field> f{FStr("state", what), FStr("station", kv.first)};
        if (m != st.per_med.end()) f.push_back(FNum("median_deg", m->second, 2));
        if (w != fit_worst_.end()) f.push_back(FNum("worst_deg", w->second, 2));
        f.push_back(FInt("inliers", kv.second));
        f.push_back(FNum("inlier_deg", INLIER, 1));
        auto mt = meter.find(kv.first);
        if (mt != meter.end() && mt->second.shown.size() >= kMeterMin && mt->second.after.size() >= kMeterMin) {
          f.push_back(FNum("shown_mm", Median(mt->second.shown), 1));
          f.push_back(FNum("later_mm", Median(mt->second.after), 1));
          all_s.insert(all_s.end(), mt->second.shown.begin(), mt->second.shown.end());
          all_a.insert(all_a.end(), mt->second.after.begin(), mt->second.after.end());
        }
        emit_("align.station_fit", f);
      }
      std::vector<Field> f{FStr("state", what), FNum("duration_s", now - fit_t_, 0)};
      if (all_s.size() >= kMeterMin && all_a.size() >= kMeterMin) {
        f.push_back(FNum("shown_mm", Median(all_s), 1));
        f.push_back(FNum("later_mm", Median(all_a), 1));
        f.push_back(FNum("later_s", kMeterAfter, 0));
      }
      emit_("align.fit_report", f);
    };
    if (locked_) {
      sum_t_ = -1;
      if (fit_t_ < 0) { fit_t_ = now; fit_worst_.clear(); solver_.TakeMeter(); }
      for (auto &kv : st.per_med) fit_worst_[kv.first] = std::max(fit_worst_[kv.first], kv.second);
      if (now - fit_t_ >= kFitReportEvery) {
        fit_line("locked");
        fit_t_ = now;
        fit_worst_.clear();
      }
    } else {
      if (fit_t_ >= 0 && st.has_per) fit_line("lock_lost");
      fit_t_ = -1;
      solver_.TakeMeter();  // meter values outside a lock are dropped
      Spots sp = spots();
      if (sum_t_ < 0) { sum_t_ = now; sum_sp_ = sp; sum_n_ = 0; }
      else if (now - sum_t_ >= (sum_n_ ? kAcquiringEvery : kAcquiringFirst)) {
        if (sp.frames > sum_sp_.frames) {
          std::vector<Field> f{FNum("duration_s", now - sum_t_, 0)};
          SpotFields(sum_sp_, sp, f);
          emit_("spots.acquiring", f);
        }
        sum_t_ = now; sum_sp_ = sp; sum_n_++;
      }
    }
    X4 x = solver_.x();
    if (TwoFit(solver_.has_x(), st) && st.cond && st.has_med && st.med < kStateSaveMed && now - last_save_ > kStateSaveEvery) {
      last_save_ = now;
      SaveState(x, cs);
    }
    // Pose delay estimate: every 15 s with a pinned alignment whose median miss is under 0.4 deg.
    if (cfg_.learn_timing && solver_.has_x() && st.cond && st.has_med && st.med < kTimingMed && now - last_timing_ > kTimingEvery) {
      last_timing_ = now;
      std::vector<std::string> keys;
      std::vector<V3> S, Z;
      solver_.Stations(keys, S, Z);
      double best;
      int n;
      PoseTiming::Split sp;
      bool ok;
      double cur = pose_delay_;
      {
        std::lock_guard<std::mutex> g(net_);
        ok = timing_.Estimate(poses_, x, S, Z, cur, !timing_learned_, best, n, sp, solver_.dot_size());
      }
      if (!ok && std::isfinite(sp.left) && now - split_said_ >= kTimingUnsureEvery) {
        split_said_ = now;
        std::vector<Field> f{FNum("left_ms", sp.left * 1000, 1), FNum("right_ms", sp.right * 1000, 1)};
        if (std::isfinite(sp.ci)) f.push_back(FNum("ci_ms", sp.ci * 1000, 1));
        f.push_back(FNum("pose_delay_ms", cur * 1000, 1));
        emit_("timing.unsure", f);
      }
      if (ok) {
        // The step takes the estimate in proportion to the turning it saw, both ways.
        double e = timing_learned_ ? cur + std::min(1.0, 2.0 * std::min(sp.nl, sp.nr) / kTimingFullN) * (best - cur)
                                   : best;
        e = std::max(kPoseDelayMin, std::min(kPoseDelayMax, e));
        pose_delay_ = e;
        if (std::fabs(e - cur) > 1e-4) {
          std::lock_guard<std::mutex> g(net_);
          Retime(cur, e);
        }
        bool first = !timing_learned_;
        timing_learned_ = true;
        std::string sys;
        {
          std::lock_guard<std::mutex> g(st_m_);
          sys = streamer_;
        }
        if (!sys.empty()) {
          std::lock_guard<std::mutex> g(st_m_);
          timings_[sys] = e;
        }
        if (first || !(std::fabs(e - timing_said_) < kTimingSay)) {
          timing_said_ = e;
          emit_("timing.estimate", {FStr("streamer", sys), FNum("pose_delay_ms", e * 1000, 2),
                                    FNum("best_ms", best * 1000, 2), FNum("ci_ms", sp.ci * 1000, 2), FInt("sightings", n),
                                    FNum("left_ms", sp.left * 1000, 2), FInt("left_n", (int64_t)sp.nl),
                                    FNum("right_ms", sp.right * 1000, 2), FInt("right_n", (int64_t)sp.nr),
                                    FBool("first", first)});
        }
      }
    }
    if (now - last_level_ >= kLevelStepEvery) {
      last_level_ = now;
      LevelStep(raw, now);
    }
    if (now - last_place_ >= (place_sess_.empty() ? kPlaceEveryFirst : kPlaceEvery) && TwoFit(solver_.has_x(), st) &&
        st.cond) {
      last_place_ = now;
      PlaceStep(raw, now);
    }
    if (now - last_check_ >= kLevelCheckEvery && TwoFit(solver_.has_x(), st) && st.cond) {
      last_check_ = now;
      LevelCheck(now);
    }
  }
  // Slew toward the alignment, faster while the head turns or walks (kSlew*); a correction over kJumpApply applies at once.
  Transform out;
  if (!solver_.has_x()) return out;
  X4 x = solver_.x();
  if (!have_applied_) { applied_ = x; have_applied_ = true; }
  else if (!paused_) {
    V3 h{0, 1.5, 0};
    double th, w = 0, v = 0;
    if (poses_.Latest(h, &th)) {
      M3 R0;
      V3 p0;
      if (!poses_.Speed(th, w)) w = 0;
      if (poses_.At(th - 0.1, R0, p0)) v = norm(h - p0) / 0.1;
    }
    X4 dx = {Wrap(x[0] - applied_[0]), x[1] - applied_[1], x[2] - applied_[2], x[3] - applied_[3]};
    V3 at{applied_[1], applied_[2], applied_[3]};
    double d = norm(Ry(dx[0]) * (h - at) + at + V3{dx[1], dx[2], dx[3]} - h);
    if (d > kJumpApply) applied_ = x;
    else if (d > 1e-6) {
      double s = std::min(1.0, (kSlewStill + kSlewTurn * w + kSlewWalk * v) * 0.05 / d);
      for (int i = 0; i < 4; i++) applied_[i] += dx[i] * s;
    }
  }
  M3 C; V3 tc;
  frame_.Rotation(C, tc);
  M3 R = Ry(applied_[0]);
  out.active = true;
  out.q = ToQuat(R * C);
  out.t = R * tc + V3{applied_[1], applied_[2], applied_[3]};
  return out;
}

EngineCore::Status EngineCore::GetStatus(double now) {
  Status s;
  Spots sp = spots();
  if (now - rate_t_ >= kRateEvery) {
    long f = nframes_;
    if (rate_t_ > 0) {
      double dt = now - rate_t_;
      cam_fps_ = (f - rate_f_) / dt;
      spot_rate_ = (sp.seen - rate_sp_.seen) / dt;
      sight_rate_ = (sp.used - rate_sp_.used) / dt;
    }
    rate_t_ = now; rate_f_ = f; rate_sp_ = sp;
  }
  s.cam_fps = cam_fps_;
  s.spot_rate = spot_rate_;
  s.sight_rate = sight_rate_;
  double th;
  V3 h;
  s.head_still = poses_.Latest(h, &th) && poses_.Still(th);
  // Frozen: still for kFrozen while lamp spots in the camera images move.
  if (!s.head_still || !(cam_fps_ > kStillFps)) still_since_ = -1;
  else if (still_since_ < 0) still_since_ = now;
  long moved, stayed;
  {
    std::lock_guard<std::mutex> g(net_);
    moved = img_moved_;
    stayed = img_still_;
  }
  bool frozen = still_since_ >= 0 && now - still_since_ >= kFrozen && moved >= 20 && moved > 3 * stayed;
  if (frozen) {
    s.head_still = 2;
    if (!frozen_said_)
      emit_("head.frozen", {FNum("still_s", now - still_since_, 0), FInt("lamp_spots_moved", moved),
                            FInt("lamp_spots_still", stayed)});
  }
  frozen_said_ = frozen || (frozen_said_ && still_since_ >= 0);
  s.has_x = solver_.has_x();
  s.x = solver_.x();
  s.pose_delay = pose_delay_;
  s.timing_learned = timing_learned_;
  {
    std::lock_guard<std::mutex> g(net_);
    s.rtt = clock_.rtt();
  }
  StepStat st;
  {
    std::lock_guard<std::mutex> g(st_m_);
    st = last_st_;
  }
  s.cond = st.cond;
  s.n = st.n;
  s.med = st.has_med ? st.med : -1;
  s.locked = s.has_x && locked_;
  s.locked_for = lock_time_ >= 0 ? now - lock_time_ : -1;
  if (s.has_x && have_applied_) {
    V3 hp{0, 1.5, 0};
    poses_.Latest(hp);
    X4 dx = {Wrap(s.x[0] - applied_[0]), s.x[1] - applied_[1], s.x[2] - applied_[2], s.x[3] - applied_[3]};
    V3 at{applied_[1], applied_[2], applied_[3]};
    s.lag_cm = norm(Ry(dx[0]) * (hp - at) + at + V3{dx[1], dx[2], dx[3]} - hp) * 100;
  }
  std::vector<std::string> keys;
  std::vector<V3> S, Z;
  solver_.Stations(keys, S, Z);
  s.nstations = (int)keys.size();
  V3 head;
  bool hh = poses_.Latest(head);
  for (size_t i = 0; i < keys.size(); i++) {
    Status::St e;
    e.serial = keys[i];
    e.anchor = sfile_.loaded && keys[i] == sfile_.anchor;
    e.measured = solver_.measured(keys[i]);
    auto it = st.per.find(keys[i]);
    e.support = it == st.per.end() ? 0 : it->second;
    auto lt = st.last.find(keys[i]);
    e.last_seen = lt == st.last.end() ? -1 : std::max(0.0, now - lt->second);
    if (s.has_x && hh) e.dist = norm(Ry(s.x[0]) * S[i] + V3{s.x[1], s.x[2], s.x[3]} - head);
    s.st.push_back(e);
  }
  return s;
}

}  // namespace lhsync
