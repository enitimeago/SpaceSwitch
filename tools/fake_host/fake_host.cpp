#include "tools/fake_host/fake_host.h"

#include <cmath>

#include "core/util/json.h"
#include "platform/clock.h"

namespace lhsync {
namespace fake_host {

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr size_t kAppliesKept = 4096;

V3 Vec(const JVal *v, V3 def) {
  if (!v || v->t != JVal::Arr || v->a.size() != 3) return def;
  return {v->a[0].num(), v->a[1].num(), v->a[2].num()};
}

Quat Rot(const JVal *v) {
  Quat q;
  if (!v || v->t != JVal::Arr || v->a.size() != 4) return q;
  q.w = v->a[0].num(1);
  q.x = v->a[1].num();
  q.y = v->a[2].num();
  q.z = v->a[3].num();
  return q;
}

std::string Str(const JVal &o, const char *k, const std::string &def = std::string()) {
  const JVal *v = o.get(k);
  return v && v->t == JVal::Str ? v->s : def;
}

bool Bool(const JVal &o, const char *k, bool def) {
  const JVal *v = o.get(k);
  return v && v->t == JVal::Bool ? v->b : def;
}

double Num(const JVal &o, const char *k, double def) {
  const JVal *v = o.get(k);
  return v && v->t == JVal::Num ? v->n : def;
}

bool ParsePath(const JVal &o, PosePath *out, std::string *error) {
  PosePath p;
  p.path = Str(o, "path", "none");
  p.center = Vec(o.get(p.path == "still" ? "p" : "center"), V3{0, 1.7, 0});
  p.q = Rot(o.get("q"));
  p.radius_m = Num(o, "radius_m", p.radius_m);
  p.period_s = Num(o, "period_s", p.period_s);
  p.rate_hz = Num(o, "rate_hz", p.rate_hz);
  if (p.path == "list") {
    const JVal *l = o.get("poses");
    if (l && l->t == JVal::Arr) {
      for (const JVal &e : l->a) {
        if (e.t != JVal::Arr || e.a.size() != 8) {
          if (error) *error = "a pose of a list is not [t, qw, qx, qy, qz, x, y, z]";
          return false;
        }
        PoseKey k;
        k.t = e.a[0].num();
        k.q = Quat{e.a[1].num(1), e.a[2].num(), e.a[3].num(), e.a[4].num()};
        k.p = V3{e.a[5].num(), e.a[6].num(), e.a[7].num()};
        p.poses.push_back(k);
      }
    }
  } else if (p.path != "none" && p.path != "still" && p.path != "circle") {
    if (error) *error = "unknown path " + p.path;
    return false;
  }
  if (p.rate_hz <= 0 || p.period_s <= 0) {
    if (error) *error = "rate_hz and period_s must be above 0";
    return false;
  }
  *out = p;
  return true;
}

// The pose of a path at t; false when the path gives none at t.
bool PoseAt(const PosePath &p, double t, Quat &q, V3 &v) {
  if (p.path == "still") {
    q = p.q;
    v = p.center;
    return true;
  }
  if (p.path == "circle") {
    double a = 2 * kPi * t / p.period_s;
    v = V3{p.center.x + p.radius_m * std::cos(a), p.center.y, p.center.z + p.radius_m * std::sin(a)};
    q = Quat{std::cos(a / 2), 0, std::sin(a / 2), 0};
    return true;
  }
  return false;
}

}  // namespace

bool ParseScript(const std::string &json, Script *out, std::string *error) {
  JVal v;
  if (!JParse(json, v) || v.t != JVal::Obj) {
    if (error) *error = "the script is not a JSON object";
    return false;
  }
  Script s;
  s.name = Str(v, "name", s.name);
  s.title = Str(v, "title", s.title);
  if (const JVal *h = v.get("hmd")) {
    s.hmd.present = Bool(*h, "present", true);
    s.hmd.lighthouse_tracked = Bool(*h, "lighthouse_tracked", false);
    s.hmd.model = Str(*h, "model");
    s.hmd.serial = Str(*h, "serial");
    s.hmd.streamer = Str(*h, "streamer");
  }
  if (const JVal *d = v.get("devices")) {
    for (const JVal &e : d->a) {
      DeviceScript ds;
      ds.device.id = (int)Num(e, "id", 0);
      ds.device.serial = Str(e, "serial");
      ds.device.receiver = Str(e, "receiver");
      if (const JVal *p = e.get("pose"))
        if (!ParsePath(*p, &ds.pose, error)) return false;
      s.devices.push_back(ds);
    }
  }
  if (const JVal *st = v.get("stations")) {
    for (const JVal &e : st->a) {
      StationStep step;
      step.t = Num(e, "t", 0);
      step.present = Bool(e, "present", true);
      if (const JVal *l = e.get("stations")) {
        for (const JVal &x : l->a) {
          StationPose p;
          p.serial = Str(x, "serial");
          p.p = Vec(x.get("p"), V3{0, 0, 0});
          p.R = ToM3(Rot(x.get("q")));
          p.channel = (int)Num(x, "channel", 0);
          int g = (int)Num(x, "generation", 0);
          p.generation = g == 1 ? Generation::V1 : g == 2 ? Generation::V2 : Generation::Unknown;
          step.stations.push_back(p);
        }
      }
      s.stations.push_back(step);
    }
  }
  if (const JVal *h = v.get("head"))
    if (!ParsePath(*h, &s.head, error)) return false;
  if (const JVal *w = v.get("warnings"))
    for (const JVal &e : w->a)
      if (e.t == JVal::Str) s.warnings.push_back(e.s);
  s.start_failures = (int)Num(v, "start_failures", 0);
  s.start_error = Str(v, "start_error", s.start_error);
  if (const JVal *st = v.get("stats")) {
    s.stats.section = Str(*st, "section");
    if (const JVal *f = st->get("flags"))
      for (auto &kv : f->o) s.stats.flags.push_back({kv.first, kv.second.b});
    if (const JVal *n = st->get("numbers"))
      for (auto &kv : n->o) s.stats.numbers.push_back({kv.first, kv.second.num()});
  }
  *out = s;
  return true;
}

FakeHost::FakeHost(Script script)
    : name_(script.name), title_(script.title), script_(std::move(script)), t0_(platform::MonotonicSeconds()) {}

FakeHost::~FakeHost() { Stop(); }

HmdInfo FakeHost::Hmd() {
  std::lock_guard<std::mutex> g(m_);
  return script_.hmd;
}

std::vector<HostDevice> FakeHost::Devices() {
  std::lock_guard<std::mutex> g(m_);
  std::vector<HostDevice> out;
  for (const DeviceScript &d : script_.devices) out.push_back(d.device);
  return out;
}

bool FakeHost::Start(HostPoseSink *sink, std::string *error) {
  start_calls_++;
  {
    std::lock_guard<std::mutex> g(m_);
    if (script_.start_failures > 0) {
      script_.start_failures--;
      if (error) *error = script_.start_error;
      return false;
    }
  }
  if (started_) return true;
  sink_ = sink;
  started_ = true;
  starts_++;
  run_ = true;
  double start = platform::MonotonicSeconds();
  poses_ = std::thread([this, start] { PoseLoop(start); });
  return true;
}

void FakeHost::Stop() {
  if (!started_) return;
  run_ = false;
  if (poses_.joinable()) poses_.join();
  {
    std::lock_guard<std::mutex> g(sink_m_);
    sink_ = nullptr;
  }
  started_ = false;
  stops_++;
}

bool FakeHost::Stations(StationSnapshot &out) {
  stations_calls_++;
  std::lock_guard<std::mutex> g(m_);
  const StationStep *step = nullptr;
  if (stations_override_) {
    step = &override_;
  } else {
    double t = platform::MonotonicSeconds() - t0_;
    for (const StationStep &s : script_.stations)
      if (s.t <= t) step = &s;
  }
  if (!step || !step->present) return false;
  out = StationSnapshot();
  out.stations = step->stations;
  out.level = step->level;
  out.origin = StationOrigin::Runtime;
  return true;
}

void FakeHost::Apply(const Transform &x, bool hide_unplaced) {
  std::lock_guard<std::mutex> g(m_);
  ApplyCall c;
  c.t = platform::MonotonicSeconds();
  c.x = x;
  c.hide = hide_unplaced;
  if (x.active && first_active_ < 0) first_active_ = c.t;
  apply_count_++;
  applies_.push_back(c);
  if (applies_.size() > kAppliesKept) applies_.erase(applies_.begin(), applies_.begin() + kAppliesKept / 2);
}

std::vector<std::string> FakeHost::Warnings() {
  std::lock_guard<std::mutex> g(m_);
  return script_.warnings;
}

HostStats FakeHost::Stats() {
  std::lock_guard<std::mutex> g(m_);
  return script_.stats;
}

void FakeHost::StartApp() { start_apps_++; }

bool FakeHost::SetInputCapture(bool on, std::string *error) {
  if (!on) {
    capture_ends_++;
    capture_ = false;
    return true;
  }
  std::lock_guard<std::mutex> g(m_);
  if (!capture_error_.empty()) {
    if (error) *error = capture_error_;
    return false;
  }
  capture_starts_++;
  capture_ = true;
  return true;
}

void FakeHost::Hands(HostHand out[2]) {
  std::lock_guard<std::mutex> g(m_);
  for (int h = 0; h < 2; h++) {
    out[h] = hands_[h];
    if (!capture_) {
      int device = out[h].device;
      out[h] = HostHand();
      out[h].device = device;
    }
  }
}

void FakeHost::SetHand(int hand, const HostHand &h) {
  std::lock_guard<std::mutex> g(m_);
  hands_[hand ? 1 : 0] = h;
}

void FakeHost::SetCaptureError(const std::string &error) {
  std::lock_guard<std::mutex> g(m_);
  capture_error_ = error;
}

void FakeHost::SetHmd(const HmdInfo &hmd) {
  std::lock_guard<std::mutex> g(m_);
  script_.hmd = hmd;
}

void FakeHost::SetStations(const std::vector<StationPose> &stations, bool present) {
  std::lock_guard<std::mutex> g(m_);
  stations_override_ = true;
  override_.present = present;
  override_.stations = stations;
}

bool FakeHost::EmitHeadPose(double t, const Quat &q, V3 p) {
  std::lock_guard<std::mutex> g(sink_m_);
  HostPoseSink *s = sink_;
  if (!s) return false;
  s->OnHeadPose(t, q, p);
  return true;
}

bool FakeHost::EmitDevicePose(int device, double t, V3 p, const Quat &q) {
  std::lock_guard<std::mutex> g(sink_m_);
  HostPoseSink *s = sink_;
  if (!s) return false;
  s->OnDevicePose(device, t, p, q);
  return true;
}

size_t FakeHost::apply_count() const {
  std::lock_guard<std::mutex> g(m_);
  return apply_count_;
}

std::vector<ApplyCall> FakeHost::applies() const {
  std::lock_guard<std::mutex> g(m_);
  return applies_;
}

double FakeHost::first_active_apply() const {
  std::lock_guard<std::mutex> g(m_);
  return first_active_;
}

void FakeHost::PoseLoop(double start) {
  PosePath head;
  std::vector<DeviceScript> devs;
  {
    std::lock_guard<std::mutex> g(m_);
    head = script_.head;
    devs = script_.devices;
  }
  double rate = head.path == "none" ? 0 : head.rate_hz;
  for (const DeviceScript &d : devs)
    if (d.pose.path != "none" && d.pose.rate_hz > rate) rate = d.pose.rate_hz;
  if (rate <= 0) rate = 50;
  size_t next_key = 0;
  while (run_) {
    double now = platform::MonotonicSeconds();
    double t = now - start;
    Quat q;
    V3 p;
    if (head.path == "list") {
      while (next_key < head.poses.size() && head.poses[next_key].t <= t) {
        const PoseKey &k = head.poses[next_key++];
        EmitHeadPose(start + k.t, k.q, k.p);
      }
    } else if (PoseAt(head, t, q, p)) {
      EmitHeadPose(now, q, p);
    }
    for (const DeviceScript &d : devs)
      if (PoseAt(d.pose, t, q, p)) EmitDevicePose(d.device.id, now, p, q);
    platform::SleepMs((int)(1000 / rate));
  }
}

}  // namespace fake_host
}  // namespace lhsync
