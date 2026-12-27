// EngineCore inputs: the rig, camera frames, head poses, lighthouse device poses, station poses.
#include "core/engine/engine_core.h"

#include <algorithm>
#include <cmath>
#include <limits>

#include "core/engine/record_lines.h"
#include "core/link/protocol.h"
#include "core/math/linalg.h"

namespace lhsync {

bool EngineCore::SetCalibration(const std::string &json, std::string *err) {
  std::lock_guard<std::mutex> g(net_);
  CameraRig rig;
  RigTraits traits;
  if (!ParseRig(json, rig, traits, err)) return false;
  rig_ = rig;
  traits_ = traits;
  have_optics_ = true;
  std::string left_out = rig_.Unused();
  if (!left_out.empty()) emit_("rig.cameras_unused", {FStr("cameras", left_out)});
  // The frame grid uses the rig's listed periods; learned when the list is empty or learn_grid is set.
  grid_periods_ = cfg_.learn_grid ? std::vector<double>() : traits_.grid_periods_s;
  solver_.SetDimDots(traits_.dim_dots);
  grid_ = FrameGrid(grid_periods_);
  grid_logged_.clear();
  return true;
}

void EngineCore::HeadsetReset() {
  std::lock_guard<std::mutex> g(net_);
  clock_.Clear();
  grid_ = FrameGrid(grid_periods_);
  grid_logged_.clear();
  waiting_.clear();
}

// Head samples on the headset's clock, mapped by the clock that maps the camera frames: samples and frames share one
// time base.
bool EngineCore::OnHmdSample(double hs, const Quat &q, V3 p, double now, double *pc_out) {
  double pc;
  {
    std::lock_guard<std::mutex> g(net_);
    if (cfg_.arrival_clock || !clock_.Map(hs, pc)) return false;
  }
  pc = StampTime(pc);
  if (pc > now + 0.05 || pc < now - 2) return false;
  poses_.Add(pc, q, p);
  hmd_src_ = 2;
  if (pc_out) *pc_out = pc;
  return true;
}

void EngineCore::OnHmdPose(double t, const Quat &q, V3 p) {
  poses_.Add(t, q, p);
  hmd_src_ = 1;
}

bool EngineCore::OnBodyPose(int dev, double t, V3 raw) {
  std::lock_guard<std::mutex> g(body_m_);
  double &last = body_last_[dev];
  if (t - last < kBodyEvery) return false;
  last = t;
  body_.push_back({t, dev, raw});
  while (!body_.empty() && body_.front().t < t - ACQ_WIN) body_.pop_front();
  return true;
}

// Median over 0.1 s steps of the nearest worn or held lighthouse device's horizontal distance from the head under
// alignment x.
double EngineCore::BodyDist(const X4 &x) {
  std::vector<BodyS> b;
  {
    std::lock_guard<std::mutex> g(body_m_);
    b.assign(body_.begin(), body_.end());
  }
  M3 C;
  V3 tc;
  frame_.Rotation(C, tc);
  double c = std::cos(x[0]), s = std::sin(x[0]);
  std::map<long long, double> nearest;
  for (const BodyS &e : b) {
    M3 R;
    V3 h;
    if (!poses_.At(e.t, R, h)) continue;
    V3 q = RyMul(c, s, C * e.p + tc) + V3{x[1], x[2], x[3]};
    double d = std::hypot(q.x - h.x, q.z - h.z);
    auto it = nearest.emplace((long long)std::floor(e.t * 10), d).first;
    it->second = std::min(it->second, d);
  }
  if (nearest.size() < kBodyMin) return NAN;
  std::vector<double> v;
  for (auto &kv : nearest) v.push_back(kv.second);
  return Median(v);
}

// Correlation of the worn or held lighthouse devices' horizontal steps (about 0.3 s each) with the head's over the same
// times under alignment x, all devices together.
double EngineCore::BodyMotion(const X4 &x, double &moved) {
  std::vector<BodyS> b;
  {
    std::lock_guard<std::mutex> g(body_m_);
    b.assign(body_.begin(), body_.end());
  }
  moved = 0;
  if (b.size() < kBodyMin) return NAN;
  M3 C;
  V3 tc;
  frame_.Rotation(C, tc);
  double c = std::cos(x[0]), s = std::sin(x[0]), num = 0, nh = 0, nd = 0;
  std::map<int, std::vector<const BodyS *>> per;
  for (const BodyS &e : b) per[e.dev].push_back(&e);
  for (auto &kv : per) {
    const std::vector<const BodyS *> &v = kv.second;
    for (size_t i = 0, j = 0; i < v.size(); i = j) {
      for (j = i + 1; j < v.size() && v[j]->t - v[i]->t < kBodyStep; j++) {}
      if (j >= v.size()) break;
      if (v[j]->t - v[i]->t > kBodyStepMax) continue;
      M3 R;
      V3 h0, h1;
      if (!poses_.At(v[i]->t, R, h0) || !poses_.At(v[j]->t, R, h1)) continue;
      V3 dq = RyMul(c, s, C * (v[j]->p - v[i]->p)), dh = h1 - h0;
      num += dh.x * dq.x + dh.z * dq.z;
      nh += dh.x * dh.x + dh.z * dh.z;
      nd += dq.x * dq.x + dq.z * dq.z;
    }
  }
  M3 R;
  V3 h0, h1;
  for (double t = b.front().t; t + kBodyStep <= b.back().t; t += kBodyStep)
    if (poses_.At(t, R, h0) && poses_.At(t + kBodyStep, R, h1)) moved += std::hypot(h1.x - h0.x, h1.z - h0.z);
  return nh > 0 && nd > 0 ? num / std::sqrt(nh * nd) : NAN;
}

void EngineCore::OnCameraFrame(double pc, const CameraFrame &frame) {
  if (OnFrame(pc, frame) && digest_) DigestFrame();
}

bool EngineCore::OnFrame(double pc, const CameraFrame &frame) {
  const int cam = frame.cam;
  int nb = frame.nblobs;
  std::lock_guard<std::mutex> g(net_);
  if (have_optics_ && !rig_.Used(cam)) return false;  // an unused camera gets no frame grid
  nframes_++;
  double hs = frame.t_us / 1e6;
  fd_ = FrameDigest();
  fd_.cam = cam;
  fd_.hs = hs;
  if (cfg_.arrival_clock) clock_.AddArrival(pc, hs);
  double lag = 0;
  // Exact frame times (RigTraits::exact_time) are the frames' own; detection times lose the poll lag through the frame
  // grid.
  bool grid_lag = nb >= 0 && grid_.Lag(cam, hs, lag);
  if (traits_.exact_time) lag = 0;
  bool have_lag = nb >= 0 && (traits_.exact_time || grid_lag);
  fd_.grid_lag = grid_lag;
  fd_.lag = lag;
  fd_.have_lag = have_lag;
  fd_.period = grid_.period(cam);
  if (nb >= 0) {  // camera.frame_period when the period is found or changes
    double p = grid_.period(cam), &was = grid_logged_[cam];
    if (p > 0 && std::fabs(p - was) > 0.0001) {
      emit_("camera.frame_period", {FInt("camera", cam), FNum("period_ms", p * 1000, 3)});
      was = p;
    }
  }
  if (nb < 0) return true;
  std::vector<Spot> bl = frame.spots;
  nb = (int)bl.size();
  spots_.frames++;
  spots_.seen += nb;
  if (!settled_) {
    spots_.unsettled += nb;
    return true;
  }
  if (!have_optics_) { spots_.other += nb; return true; }
  double hg = have_lag ? hs - lag : std::numeric_limits<double>::quiet_NaN();  // frame time, headset clock
  if (have_lag && grid_.period(cam) > 0) solver_.SetFramePeriod(grid_.period(cam));
  double grid_pc;
  if (!clock_.Map(hs - (have_lag ? lag : 0.0), grid_pc)) { spots_.other += nb; return true; }
  fd_.mapped = true;
  fd_.grid_pc = grid_pc;
  double pose_delay = pose_delay_;
  double t = grid_pc - pose_delay - (have_lag ? 0.0 : kLagFallback);
  waiting_.push_back({pc, t, hg, grid_pc, cam, have_lag, std::move(bl)});
  // The frames whose head pose is in (a pose after their pose time) or that waited kPoseWait, oldest first.
  while (!waiting_.empty()) {
    V3 lp;
    double lt;
    const Shot &f = waiting_.front();
    if (!(pc - f.pc >= kPoseWait || (poses_.Latest(lp, &lt) && lt > f.t))) break;
    Use(f);
    waiting_.pop_front();
  }
  return true;
}

void EngineCore::Use(const Shot &f) {
  const double t = f.t, hg = f.hg, grid_pc = f.grid_pc;
  const int cam = f.cam, nb = (int)f.bl.size();
  const bool have_lag = f.have_lag;
  const std::vector<Spot> &bl = f.bl;
  M3 R; V3 p;
  double w;
  if (!poses_.At(t, R, p) || !poses_.Speed(t, w)) { spots_.other += nb; return; }
  bool still = poses_.Still(t);
  {  // lamp spots against a still head pose (the frozen check)
    std::vector<std::pair<double, double>> big;
    for (const Spot &b : bl)
      if (b.npx >= kLampPx) big.push_back({b.x10 / 10.0, b.y10 / 10.0});
    auto &prev = prev_big_[cam];
    if (!still) img_moved_ = img_still_ = 0;
    else if (!prev.empty())
      for (auto &q : big) {
        double d = 1e9;
        for (auto &o : prev) d = std::min(d, std::hypot(q.first - o.first, q.second - o.second));
        img_still_ += d <= 3;
        img_moved_ += d > 10;
      }
    prev = big;
  }
  if (still) { spots_.still += nb; return; }
  M3 Rc;
  V3 tc;
  if (have_lag && w <= kWmax && rig_.Pose(cam, Rc, tc)) solver_.AddFrame(t, hg, cam, p + R * tc, R * Rc);
  for (const Spot &b : bl) {
    int x10 = b.x10, y10 = b.y10, npx = b.npx;
    if (npx > traits_.blob_px_max) { spots_.big++; continue; }
    V3 o, d, o1, d1, o2, d2;
    if (!rig_.Ray(cam, x10 / 10.0 - 0.5, y10 / 10.0 - 0.5, o, d)) { spots_.other++; continue; }
    double sr = 0;
    if (rig_.Ray(cam, x10 / 10.0 + 0.5, y10 / 10.0 - 0.5, o1, d1) &&
        rig_.Ray(cam, x10 / 10.0 - 0.5, y10 / 10.0 + 0.5, o2, d2))
      sr = npx * norm(cross(d1 - d, d2 - d));
    if (have_lag && cfg_.learn_timing) timing_.Record(grid_pc, o, d, hg, cam, b.peak >= kBright, sr);
    if (w > kWmax) { spots_.fast++; continue; }
    bool bright = b.peak >= kBright;
    if (probe_) probe_({t, cam, p + R * o, R * d, bright, sr, w});
    solver_.Add(t, p + R * o, R * d, hg, cam, bright, sr);  // dim ones too: they mark a starved room
    if (bright || solver_.starved()) spots_.used++;
    else spots_.dim++;
  }
}

void EngineCore::SetStationsRaw(const std::map<std::string, std::pair<V3, M3>> &raw, bool room) {
  std::map<std::string, std::pair<V3, M3>> ok;  // finite position and rotation columns of unit length; others are dropped
  for (auto &kv : raw) {
    const M3 &R = kv.second.second;
    V3 p = kv.second.first;
    bool good = std::isfinite(p.x + p.y + p.z);
    for (int c = 0; c < 3 && good; c++) {
      double n = R.m[0][c] * R.m[0][c] + R.m[1][c] * R.m[1][c] + R.m[2][c] * R.m[2][c];
      good = std::isfinite(n) && std::fabs(n - 1) < 0.01;
    }
    if (good) ok.insert(kv);
  }
  std::lock_guard<std::mutex> g(raw_m_);
  raw_ = ok;
  room_raw_ = room;
}

void EngineCore::SetChannels(const std::map<std::string, int> &ch) {
  std::lock_guard<std::mutex> g(raw_m_);
  channels_ = ch;
}

}  // namespace lhsync
