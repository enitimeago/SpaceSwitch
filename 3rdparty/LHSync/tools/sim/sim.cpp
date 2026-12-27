#include "tools/sim/sim.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <functional>

#include "core/engine/engine.h"
#include "core/engine/probe.h"
#include "core/engine/record_lines.h"
#include "core/engine/recorder.h"
#include "core/gravity/gravity_filter.h"
#include "core/util/strings.h"
#include "core/util/json.h"
#include "tools/sim/rng.h"

namespace lhsync {
namespace sim {

namespace {

constexpr double kT0 = 1000.0;      // s, service clock at the start of a scenario
constexpr double kTick = 0.05;      // s, engine tick period (20 Hz)
constexpr double kHorizon = 0.3;    // s, events are generated this far ahead of delivery
constexpr double kV1Sweep = 1.0 / 60;  // s, sweep cycle of a generation 1 station
constexpr double kV2NoChannel = 0.02;  // s, rotor period of a generation 2 station without a channel
constexpr double kDefaultShort = 1.0 / 30;  // s, short-frame period of a rig without listed periods
constexpr double kErrPointM = 2.0;  // m, error points lie this far from the head
constexpr double kClockSkip = 60.0;  // s, the clock metrics start here
constexpr double kOffCm = 10.0;     // cm, an alignment this far off counts in off_10cm_s
constexpr double kRecoverCm = 2.0;  // cm, recovered at this error
constexpr int kMaxSpots = 60;       // spots per frame line
constexpr double kGravity = 9.80665;  // m/s^2
constexpr double kGravityProcess = 0.25;  // s, GravityFilter::Process period
constexpr double kGravityStep = 1.0;      // s, GravityFilter::Step period
constexpr double kDiffStep = 0.002;       // s, step of the numeric derivatives of the IMU motion

M3 Rx(double a) {
  double c = std::cos(a), s = std::sin(a);
  M3 r;
  r.m[1][1] = c; r.m[1][2] = -s;
  r.m[2][1] = s; r.m[2][2] = c;
  return r;
}

M3 Rz(double a) {
  double c = std::cos(a), s = std::sin(a);
  M3 r;
  r.m[0][0] = c; r.m[0][1] = -s;
  r.m[1][0] = s; r.m[1][1] = c;
  return r;
}

// Rotation by the rotation vector v (rad).
M3 Rodrigues(V3 v) {
  double th = norm(v);
  M3 r;
  if (th < 1e-15) return r;
  V3 k = v * (1 / th);
  double c = std::cos(th), s = std::sin(th), C = 1 - c;
  r.m[0][0] = c + k.x * k.x * C;       r.m[0][1] = k.x * k.y * C - k.z * s; r.m[0][2] = k.x * k.z * C + k.y * s;
  r.m[1][0] = k.y * k.x * C + k.z * s; r.m[1][1] = c + k.y * k.y * C;       r.m[1][2] = k.y * k.z * C - k.x * s;
  r.m[2][0] = k.z * k.x * C - k.y * s; r.m[2][1] = k.z * k.y * C + k.x * s; r.m[2][2] = c + k.z * k.z * C;
  return r;
}

int16_t Clamp16(double v) { return (int16_t)std::max(-32768.0, std::min(32767.0, std::round(v))); }

V3 Unit(V3 v) {
  double n = norm(v);
  return n > 0 ? v * (1 / n) : V3{0, 0, 1};
}

// Station axes of a station facing dir: col 2 = -dir (the station's front is its -z axis), col 0 horizontal.
M3 Facing(V3 dir) {
  V3 z = Unit(dir) * -1.0, up{0, 1, 0};
  V3 x = cross(up, z);
  if (norm(x) < 1e-6) x = {1, 0, 0};
  x = Unit(x);
  V3 y = cross(z, x);
  M3 R;
  for (int i = 0; i < 3; i++) {
    R.m[i][0] = x[i];
    R.m[i][1] = y[i];
    R.m[i][2] = z[i];
  }
  return R;
}

double Frac(double x) { return x - std::floor(x); }

// Head pose angles: position (world), yaw, pitch, roll (deg).
struct Angles {
  V3 p;
  double yaw = 0, pitch = 0, roll = 0;
};
Angles operator-(const Angles &a, const Angles &b) {
  return {a.p - b.p, a.yaw - b.yaw, a.pitch - b.pitch, a.roll - b.roll};
}
Angles operator+(const Angles &a, const Angles &b) {
  return {a.p + b.p, a.yaw + b.yaw, a.pitch + b.pitch, a.roll + b.roll};
}

struct Ev {
  enum Kind { Pose, Frame, Ping, Body, Tick, Imu, DevPose } kind = Tick;
  double t = 0;  // s, delivery time (scenario time)
  uint64_t seq = 0;
  // Pose: stamp t, q, p. Ping: a = pc_send, b = pc_recv, c = headset s. Body: dev, p (raw).
  Quat q;
  V3 p;
  double a = 0, b = 0, c = 0;
  int dev = 0;
  CameraFrame frame;
  ImuSample imu;  // Imu: dev is the index into Scenario::imu
};
struct EvLater {
  bool operator()(const Ev &x, const Ev &y) const { return x.t != y.t ? x.t > y.t : x.seq > y.seq; }
};

// The engine's and the gravity filter's events: E lines of the recording, and the file of LHSYNC_SIM_EVENTS.
class QuietSink : public EventSink {
 public:
  FILE *file = nullptr;
  Recorder *recorder = nullptr;
  void OnEvent(const Event &e) override {
    if (file) fprintf(file, "%.3f %s\n", e.t - kT0, FormatEvent(e).c_str());
    if (recorder) recorder->Write(e.t, "E " + FormatEvent(e));
  }
};

}  // namespace

Sim3 Sim3::Inverse() const {
  Sim3 r;
  r.R = T(R);
  r.s = 1 / s;
  r.t = (r.R * t) * (-r.s);
  return r;
}

Sim3 operator*(const Sim3 &a, const Sim3 &b) {
  Sim3 r;
  r.R = a.R * b.R;
  r.s = a.s * b.s;
  r.t = a.s * (a.R * b.t) + a.t;
  return r;
}

struct Simulator::Impl {
  Scenario sc;
  CameraRig rig;
  RigTraits traits;
  std::string rig_text;
  std::vector<int> cams;
  double short_period = 0;
  bool long_frames = false;

  Sim3 A0;                 // raw -> world (headset space at the start)
  Sim3 W2R;                // world -> raw
  std::vector<M3> st_R;    // station axes, world
  std::vector<double> rotor_tau, rotor_phase;
  std::vector<double> cam_phase;
  size_t origin_station = 0;  // the station nearest the raw origin: no random placement error

  struct Seg {
    SegmentSpec spec;
    double t0 = 0;
    double cx = 0, cz = 0;  // centre of the free motion
    Angles entry, offset;
    V3 to;                  // Walk: end position
  };
  std::vector<Seg> segs;
  double phi[6] = {};
  struct Move {
    double t;
    Sim3 J;  // cumulative headset space move from this time on (from t + dur on)
    double dur = 0;  // Drift: J0 moves evenly to J over [t, t + dur) by yaw and tm
    Sim3 J0;
    double yaw = 0;
    V3 tm;
  };
  std::vector<Move> moves;

  // Noise streams.
  Rng r_pixel, r_pose, r_delay, r_clock, r_link, r_poll, r_dim, r_flash, r_worn, r_mean;

  Impl(uint64_t seed)
      : r_pixel(seed, "pixel"), r_pose(seed, "pose"), r_delay(seed, "pose_delay"), r_clock(seed, "clock"),
        r_link(seed, "link"), r_poll(seed, "poll"), r_dim(seed, "dim_blobs"), r_flash(seed, "sync_flash"),
        r_worn(seed, "worn"), r_mean(seed, "mean") {}

  double Hs(double t) const { return (kT0 + t) * (1 + sc.noise.clock_drift_ppm * 1e-6) + sc.noise.clock_offset_s; }

  Angles Wander(double t, double cx, double cz) const {
    const HeadSpec &h = sc.head;
    const double tw = 2 * kPi;
    Angles a;
    a.p = {cx + h.radius_m * std::sin(tw * t / 23.0 + phi[0]), h.height_m + 0.03 * std::sin(tw * t / 5.3 + phi[2]),
           cz + h.radius_m * std::sin(tw * t / 31.0 + phi[1])};
    a.yaw = h.spin_dps * t + h.look_deg * std::sin(tw * t / h.look_period_s + phi[3]);
    a.pitch = h.pitch_deg + h.pitch_swing_deg * std::sin(tw * t / 9.7 + phi[4]);
    a.roll = 3.0 * std::sin(tw * t / 13.1 + phi[5]);
    return a;
  }

  Angles SegAt(const Seg &g, double t) const {
    switch (g.spec.kind) {
      case SegmentSpec::Still: return g.entry;
      case SegmentSpec::Turn: {
        Angles a = g.entry;
        double turned = std::min(g.spec.rate_dps * (t - g.t0), std::fabs(g.spec.turn_deg));
        a.yaw += g.spec.turn_deg < 0 ? -turned : turned;
        return a;
      }
      case SegmentSpec::Walk: {
        Angles a = g.entry;
        double f = std::min(1.0, std::max(0.0, (t - g.t0) / g.spec.duration_s));
        a.p = g.entry.p + (g.to - g.entry.p) * f;
        return a;
      }
      default: return Wander(t, g.cx, g.cz) + g.offset;
    }
  }

  void BuildPath() {
    segs.clear();
    double t = 0, cx = sc.head.center_m[0], cz = sc.head.center_m[1];
    Angles prev = Wander(0, cx, cz);
    for (const SegmentSpec &s : sc.path) {
      Seg g;
      g.spec = s;
      g.t0 = t;
      g.entry = prev;
      if (s.kind == SegmentSpec::Walk) {
        cx = s.to_center_m[0];
        cz = s.to_center_m[1];
        double d = std::hypot(cx - prev.p.x, cz - prev.p.z);
        g.spec.duration_s = std::max(0.5, d / s.speed_mps);
        g.to = Wander(t + g.spec.duration_s, cx, cz).p;
      }
      g.cx = cx;
      g.cz = cz;
      g.offset = prev - Wander(t, cx, cz);
      segs.push_back(g);
      t += g.spec.duration_s;
      prev = SegAt(g, t);
    }
    Seg last;  // the free motion continues after the listed segments
    last.t0 = t;
    last.cx = cx;
    last.cz = cz;
    last.entry = prev;
    last.offset = prev - Wander(t, cx, cz);
    segs.push_back(last);
  }

  Angles AnglesAt(double t) const {
    size_t i = 0;
    while (i + 1 < segs.size() && segs[i + 1].t0 <= t) i++;
    return SegAt(segs[i], t);
  }

  static HeadPose ToPose(const Angles &a) {
    HeadPose h;
    h.p = a.p;
    h.R = Ry(a.yaw / kDeg) * Rx(a.pitch / kDeg) * Rz(a.roll / kDeg);
    return h;
  }

  Sim3 MoveAt(double t) const {
    Sim3 J;
    for (const Move &m : moves) {
      if (m.t > t) continue;
      if (t >= m.t + m.dur) {
        J = m.J;
        continue;
      }
      double f = (t - m.t) / m.dur;
      Sim3 step;
      step.R = Ry(m.yaw * f / kDeg);
      step.t = m.tm * f;
      J = step * m.J0;
    }
    return J;
  }

  // Raw space at time t from raw space at the start.
  Sim3 RawAt(double t) const {
    Sim3 M;
    for (const RawMoveSpec &e : sc.raw_moves) {
      if (e.t_s > t) break;
      double th = e.tilt_deg / kDeg, ax = e.tilt_axis_deg / kDeg;
      Sim3 step;
      step.R = Ry(e.yaw_deg / kDeg) * Tilt(th * std::cos(ax), th * std::sin(ax));
      step.t = e.t_m;
      M = step * M;
    }
    return M;
  }

  // World to raw space at time t.
  Sim3 WorldToRaw(double t) const { return RawAt(t) * W2R; }

  V3 StationAt(size_t k, double t) const {
    V3 p = sc.stations[k].p_m;
    for (const StationMoveSpec &e : sc.station_moves)
      if (e.t_s <= t && e.station == sc.stations[k].serial) p += e.by_m;
    return p;
  }

  // Raw moves and station moves up to time t.
  size_t MovesAt(double t) const {
    size_t n = 0;
    for (const RawMoveSpec &e : sc.raw_moves) n += e.t_s <= t;
    for (const StationMoveSpec &e : sc.station_moves) n += e.t_s <= t;
    return n;
  }

  bool InBreak(double t) const {
    for (const HostEventSpec &e : sc.host_events)
      if (e.kind == HostEventSpec::Break && t >= e.t_s && t < e.t_s + e.duration_s) return true;
    return false;
  }
  bool InFreeze(double t) const {
    for (const HostEventSpec &e : sc.host_events)
      if (e.kind == HostEventSpec::Freeze && t >= e.t_s && t < e.t_s + e.duration_s) return true;
    return false;
  }

  // Placement error of station k for draw n (world frame, rigid).
  Sim3 PlaceError(size_t k, long draw) const {
    Sim3 E;
    const StationSpec &st = sc.stations[k];
    for (const ReportErrorSpec &e : sc.report_errors) {
      if (std::find(e.stations.begin(), e.stations.end(), st.serial) == e.stations.end()) continue;
      Sim3 r;
      r.R = Rodrigues(e.rot_deg * (1 / kDeg));
      r.t = e.pivot_m - r.R * e.pivot_m + e.p_m;
      E = r * E;
    }
    if (k != origin_station && (sc.noise.placement_sd_m > 0 || sc.noise.placement_sd_deg > 0)) {
      Rng g(sc.seed, "placement/" + std::to_string(draw) + "/" + st.serial);
      V3 dp{g.Normal(sc.noise.placement_sd_m), g.Normal(sc.noise.placement_sd_m), g.Normal(sc.noise.placement_sd_m)};
      V3 rv{g.Normal(sc.noise.placement_sd_deg), g.Normal(sc.noise.placement_sd_deg),
            g.Normal(sc.noise.placement_sd_deg)};
      V3 p = E.Apply(st.p_m);
      Sim3 r;
      r.R = Rodrigues(rv * (1 / kDeg));
      r.t = p - r.R * p + dp;
      E = r * E;
    }
    return E;
  }

  // The placement error the lighthouse devices at world point x carry: the errors marked "devices" of the station
  // nearest x.
  Sim3 DeviceError(V3 x) const {
    Sim3 E;
    size_t best = 0;
    for (size_t k = 1; k < sc.stations.size(); k++)
      if (norm(sc.stations[k].p_m - x) < norm(sc.stations[best].p_m - x)) best = k;
    for (const ReportErrorSpec &e : sc.report_errors) {
      if (!e.devices) continue;
      if (std::find(e.stations.begin(), e.stations.end(), sc.stations[best].serial) == e.stations.end()) continue;
      Sim3 r;
      r.R = Rodrigues(e.rot_deg * (1 / kDeg));
      r.t = e.pivot_m - r.R * e.pivot_m + e.p_m;
      E = r * E;
    }
    return E;
  }

  struct SourceState {
    bool settled;
    uint64_t epoch = 0;
    std::string room;
    long draw = 0;
  };
  SourceState SourceAt(double t) const {
    SourceState s;
    s.settled = sc.source.settled;
    s.room = sc.source.room;
    long redraws = 0;
    for (const SourceEventSpec &e : sc.source.events) {
      if (e.t_s > t) break;
      if (e.settled >= 0) s.settled = e.settled == 1;
      if (e.epoch >= 0) s.epoch = (uint64_t)e.epoch;
      if (e.has_room) s.room = e.room;
      if (e.redraw) redraws++;
    }
    long periodic = sc.noise.replace_every_s > 0 ? (long)std::floor(t / sc.noise.replace_every_s) : 0;
    s.draw = periodic * 1000 + redraws;
    return s;
  }

  StationSnapshot SnapshotAt(double t) const {
    SourceState ss = SourceAt(t);
    StationSnapshot snap;
    snap.origin = sc.source.origin == "openhouse" ? StationOrigin::OpenHouse
                  : sc.source.origin == "other"     ? StationOrigin::Other
                                                    : StationOrigin::Runtime;
    snap.held = sc.source.held;
    snap.settled = ss.settled;
    snap.epoch = ss.epoch;
    snap.room = ss.room;
    const Sim3 to_raw = WorldToRaw(t);
    for (size_t k = 0; k < sc.stations.size(); k++) {
      const StationSpec &st = sc.stations[k];
      Sim3 E = PlaceError(k, ss.draw);
      StationPose p;
      p.serial = st.serial;
      p.p = to_raw.Apply(E.Apply(StationAt(k, t)));
      p.R = to_raw.R * E.R * st_R[k];
      p.generation = st.generation == 1 ? Generation::V1 : Generation::V2;
      p.channel = st.generation == 2 ? st.channel : 0;
      snap.stations.push_back(p);
    }
    return snap;
  }

  // Pixel solid angle (sr) of camera cam.
  double PixelSr(int cam) const {
    const Lens &l = rig.cams[cam].lens;
    return 1.0 / (l.fx * l.fy);
  }

  // World point x seen by camera cam with the head at h: pixel and distance. false: not in the image.
  bool PointPixel(int cam, const HeadPose &h, V3 x, double &px, double &py, double &d, V3 *dir_world) const {
    const RigCamera &c = rig.cams[cam];
    M3 Rw = h.R * c.R;
    V3 o = h.p + h.R * c.t;
    V3 u = x - o;
    d = norm(u);
    if (!(d > 1e-6)) return false;
    if (dir_world) *dir_world = u * (1 / d);
    V3 dc = T(Rw) * (u * (1 / d));
    if (!(dc.z > 0.05)) return false;
    double lx, ly;
    if (!c.lens.Project(dc, lx, ly)) return false;
    px = c.lens.cx + (lx - c.lens.cx) / c.ir_scale;
    py = c.lens.cy + (ly - c.lens.cy) / c.ir_scale;
    return px >= 0 && py >= 0 && px < c.w && py < c.h;
  }

  bool StationPixel(size_t k, V3 station, int cam, const HeadPose &h, double &px, double &py, double &d) const {
    V3 dir;
    if (!PointPixel(cam, h, station, px, py, d, &dir)) return false;
    if (d > sc.noise.station_range_m) return false;
    double cone = std::cos(sc.noise.station_fov_deg / 2 / kDeg);
    return dot(st_R[k].col(2), dir) >= cone;  // dir: camera to station; the station faces -col(2)
  }

  bool RotorSees(size_t k, double te) const {
    return Frac((te + rotor_phase[k]) / rotor_tau[k]) < sc.noise.rotor_visible;
  }

  static Spot MakeSpot(double px, double py, int npx, int peak) {
    Spot s;
    s.x10 = (int)std::lround((px + 0.5) * 10);
    s.y10 = (int)std::lround((py + 0.5) * 10);
    s.npx = npx;
    s.peak = peak;
    return s;
  }

  CameraFrame ShortFrame(int cam, double te, unsigned seq) {
    const NoiseSpec &z = sc.noise;
    CameraFrame f;
    f.cam = cam;
    f.seq = seq;
    f.mean10 = (int)std::lround(z.short_mean10 * (1 + r_mean.Uniform(-0.02, 0.02)));
    HeadPose h = ToPose(AnglesAt(te));
    double sr = PixelSr(cam);
    std::vector<Spot> spots;
    for (size_t k = 0; k < sc.stations.size(); k++) {
      double px, py, d;
      if (!StationPixel(k, StationAt(k, te), cam, h, px, py, d)) continue;
      if (sc.stations[k].generation == 1 && r_flash.Uniform() < z.sync_flash_share) {
        int n = (int)std::min(20000.0, std::max(1.0, std::round(z.sync_flash_area_m2 / (d * d * sr))));
        spots.push_back(MakeSpot(px, py, n, 255));
      }
      if (!RotorSees(k, te)) continue;
      int n = (int)std::max(1.0, std::round(z.dot_sr_m / (d * sr)));
      // Two statements: compilers differ in the order they evaluate a call's arguments. The baseline has y drawn first.
      double ey = r_pixel.Normal(z.pixel_sd_px);
      double ex = r_pixel.Normal(z.pixel_sd_px);
      spots.push_back(MakeSpot(px + ex, py + ey, n, z.dot_peak));
    }
    for (const LampSpec &l : sc.lamps) {
      double px, py, d;
      if (!PointPixel(cam, h, l.p_m, px, py, d, nullptr)) continue;
      int n = (int)std::min(20000.0, std::max(1.0, std::round(l.area_m2 / (d * d * sr))));
      spots.push_back(MakeSpot(px, py, n, 255));
    }
    const RigCamera &c = rig.cams[cam];
    for (int i = 0; i < z.dim_blobs; i++) {
      double px = r_dim.Uniform(0, c.w), py = r_dim.Uniform(0, c.h);
      int n = 2 + r_dim.Below(7), peak = 100 + r_dim.Below(141);
      spots.push_back(MakeSpot(px, py, n, peak));
    }
    std::sort(spots.begin(), spots.end(), [](const Spot &a, const Spot &b) {
      return a.y10 != b.y10 ? a.y10 < b.y10 : a.x10 < b.x10;
    });
    if ((int)spots.size() > kMaxSpots) spots.resize(kMaxSpots);
    f.spots = spots;
    f.nblobs = (int)spots.size();
    return f;
  }

  // Frame time as the headset part reports it, and the PC arrival time (scenario time).
  void FrameTiming(double te, int64_t &t_us, double &arrival) {
    const NoiseSpec &z = sc.noise;
    double lag = 0, hs = Hs(te);
    if (traits.exact_time) hs += r_poll.Normal(z.frame_time_sd_s);
    else lag = r_poll.Uniform(0, z.poll_lag_max_s);
    t_us = (int64_t)std::llround((hs + lag) * 1e6);
    arrival = te + lag + z.link_delay_s + r_link.Exponential(z.link_jitter_s);
  }

  // Raw lighthouse space to headset space for the lighthouse devices near the head at time t.
  Sim3 TrueAlignment(double t) const {
    return MoveAt(t) * DeviceError(AnglesAt(t).p).Inverse() * A0 * RawAt(t).Inverse();
  }

  const WornSpec *Worn(int device) const {
    for (const WornSpec &w : sc.worn)
      if (w.device == device) return &w;
    return nullptr;
  }

  // Pose of a worn device in world at time t: position and device axes (yaw of the head, the mount rotation, then the
  // device's sway about its x and z axes).
  void DeviceWorld(const ImuSpec &m, double t, V3 &p, M3 &R) const {
    const WornSpec *w = Worn(m.device);
    Angles a = AnglesAt(t);
    M3 yaw = Ry(a.yaw / kDeg);
    double ph = 2 * kPi * t / m.sway_period_s, sw = m.sway_deg / kDeg;
    R = yaw * Rodrigues(m.mount_rot_deg * (1 / kDeg)) * Rx(sw * std::sin(ph)) * Rz(sw * std::sin(1.37 * ph + 1.0));
    p = a.p + yaw * (w ? w->offset_m : V3{});
  }

  // IMU place and axes in world at time t.
  void ImuWorld(const ImuSpec &m, double t, V3 &p, M3 &R) const {
    V3 pd;
    M3 Rd;
    DeviceWorld(m, t, pd, Rd);
    R = Rd * Rodrigues(m.head_imu_rot_deg * (1 / kDeg));
    p = pd + Rd * m.r_head_m;
  }

  // One IMU sample of imu device i at time t (counts) and its arrival time (scenario time).
  ImuSample MakeImu(size_t i, double t, Rng &r) const {
    const ImuSpec &m = sc.imu[i];
    const double h = kDiffStep;
    V3 p0, p1, p2;
    M3 R0, R1, R2;
    ImuWorld(m, t - h, p0, R0);
    ImuWorld(m, t, p1, R1);
    ImuWorld(m, t + h, p2, R2);
    V3 acc = (p2 - p1 * 2.0 + p0) * (1 / (h * h));
    V3 f = T(R1) * (acc + V3{0, kGravity, 0});                 // specific force, IMU axes
    V3 w = RotVec(T(R0) * R2) * (1 / (2 * h)) * kDeg;          // deg/s, IMU axes
    ImuSample s;
    for (int k = 0; k < 3; k++) {
      double raw = (f[k] + m.acc_offset_mps2[k]) / m.cal_scale[k] + m.cal_bias_mps2[k] + r.Normal(m.acc_noise_mps2);
      s.acc[k] = Clamp16(raw * m.counts_per_g / kGravity);
      s.gyro[k] = Clamp16((w[k] + m.gyro_bias_dps[k] + r.Normal(m.gyro_noise_dps)) * m.gyro_counts_per_dps);
    }
    double dev_s = (kT0 + t) * (1 + m.clock_drift_ppm * 1e-6);
    s.tick = (uint32_t)((uint64_t)std::llround(dev_s * 48e6) & 0xffffffffull);
    s.arrival = kT0 + t + m.read_delay_s + r.Exponential(m.read_jitter_s);
    return s;
  }

  // Up direction of headset space in raw lighthouse space: by transform x, and by the truth at time t; angle (deg).
  double TiltError(const Transform &x, double t) const {
    V3 up{0, 1, 0};
    V3 e = T(ToM3(x.q)) * up, g = T(TrueAlignment(t).R) * up;
    return std::atan2(norm(cross(e, g)), dot(e, g)) * kDeg;
  }
};

Simulator::Simulator() {}
Simulator::~Simulator() {}

bool Simulator::Init(const Scenario &scenario, const std::string &rig_text, std::string *error) {
  impl_.reset(new Impl(scenario.seed));
  Impl &m = *impl_;
  m.sc = scenario;
  m.rig_text = rig_text;
  std::string err;
  if (!ParseRig(rig_text, m.rig, m.traits, &err)) {
    if (error) *error = "rig: " + err;
    return false;
  }
  for (int i = 0; i < kMaxCam; i++)
    if (m.rig.Used(i)) m.cams.push_back(i);
  if (m.cams.empty()) {
    if (error) *error = "rig: no used camera";
    return false;
  }
  const Scenario &sc = m.sc;
  m.short_period = sc.cadence.short_period_s > 0          ? sc.cadence.short_period_s
                   : !m.traits.grid_periods_s.empty() ? m.traits.grid_periods_s[0]
                                                      : kDefaultShort;
  m.long_frames = sc.cadence.long_frames >= 0 ? sc.cadence.long_frames == 1 : !m.traits.grid_periods_s.empty();

  const AlignmentSpec &a = sc.alignment;
  double th = a.tilt_deg / kDeg, ax = a.tilt_axis_deg / kDeg;
  m.A0.R = Ry(a.yaw_deg / kDeg) * Tilt(th * std::cos(ax), th * std::sin(ax));
  m.A0.t = a.t_m;
  m.A0.s = a.scale;
  m.W2R = m.A0.Inverse();

  Rng setup(sc.seed, "setup");
  for (const StationSpec &st : sc.stations) {
    m.st_R.push_back(Facing(st.aim_m - st.p_m));
    m.rotor_tau.push_back(st.generation == 1 ? kV1Sweep : st.channel > 0 ? RotorPeriod(st.channel) : kV2NoChannel);
    m.rotor_phase.push_back(setup.Uniform(0, 1));
  }
  for (size_t k = 1; k < sc.stations.size(); k++)
    if (norm(m.W2R.Apply(sc.stations[k].p_m)) < norm(m.W2R.Apply(sc.stations[m.origin_station].p_m))) m.origin_station = k;
  for (size_t i = 0; i < m.cams.size(); i++) m.cam_phase.push_back(setup.Uniform(0, m.short_period));
  for (double &p : m.phi) p = setup.Uniform(0, 2 * kPi);
  m.BuildPath();

  Sim3 J;
  for (const HostEventSpec &e : sc.host_events) {
    if (e.kind == HostEventSpec::Freeze) continue;
    if (e.kind == HostEventSpec::Break && e.yaw_deg == 0 && norm(e.t_m) == 0) continue;
    Sim3 step;
    step.R = Ry(e.yaw_deg / kDeg);
    step.t = e.t_m;
    Sim3 J0 = J;
    J = step * J;
    if (e.kind == HostEventSpec::Drift) m.moves.push_back({e.t_s, J, e.duration_s, J0, e.yaw_deg, e.t_m});
    else m.moves.push_back({e.kind == HostEventSpec::Break ? e.t_s + e.duration_s : e.t_s, J, 0, J0, 0, {}});
  }
  return true;
}

const CameraRig &Simulator::rig() const { return impl_->rig; }
const RigTraits &Simulator::traits() const { return impl_->traits; }
std::vector<int> Simulator::Cameras() const { return impl_->cams; }
double Simulator::ShortPeriod() const { return impl_->short_period; }
bool Simulator::RotorSees(size_t k, double te) const { return impl_->RotorSees(k, te); }
HeadPose Simulator::Head(double t) const { return Impl::ToPose(impl_->AnglesAt(t)); }
Sim3 Simulator::TrueAlignment(double t) const { return impl_->TrueAlignment(t); }
StationSnapshot Simulator::Snapshot(double t) { return impl_->SnapshotAt(t); }

bool Simulator::StationPixel(size_t k, int cam, const HeadPose &h, double &px, double &py) const {
  double d;
  return impl_->StationPixel(k, impl_->sc.stations[k].p_m, cam, h, px, py, d);
}

CameraFrame Simulator::MakeShortFrame(int cam, double te) {
  CameraFrame f = impl_->ShortFrame(cam, te, 0);
  double arrival;
  impl_->FrameTiming(te, f.t_us, arrival);
  return f;
}

void Simulator::FrameTimes(int cam, double t0, double t1, std::vector<double> &shorts,
                           std::vector<double> &longs) const {
  const Impl &m = *impl_;
  shorts.clear();
  longs.clear();
  size_t ci = std::find(m.cams.begin(), m.cams.end(), cam) - m.cams.begin();
  if (ci >= m.cams.size()) return;
  double P = m.short_period / (1 + m.sc.noise.clock_drift_ppm * 1e-6);
  long n0 = (long)std::floor((t0 - m.cam_phase[ci]) / P) - 1;
  for (long n = n0;; n++) {
    double te = m.cam_phase[ci] + n * P;
    if (te - P / 4 >= t1) break;
    if (te >= t0 && te < t1) shorts.push_back(te);
    if (m.long_frames) {
      if (te - P / 4 >= t0 && te - P / 4 < t1) longs.push_back(te - P / 4);
      if (te + P / 4 >= t0 && te + P / 4 < t1) longs.push_back(te + P / 4);
    }
  }
  std::sort(longs.begin(), longs.end());
}

bool Simulator::Run(const RunOptions &options, Metrics &mt, std::string *error) {
  Impl &m = *impl_;
  const Scenario &sc = m.sc;
  const NoiseSpec &z = sc.noise;
  mt = Metrics();

  QuietSink sink;
  if (const char *ev = std::getenv("LHSYNC_SIM_EVENTS")) sink.file = fopen(ev, "w");
  Engine::Config cfg;
  cfg.data_dir = "";
  cfg.per_headset_state = false;
  cfg.arrival_clock = false;
  cfg.learn_timing = true;
  cfg.learn_grid = false;
  Engine engine(cfg, sink);
  Recorder recorder(1e9, (size_t)1 << 40);
  if (!options.out_path.empty()) {
    JsonWriter w;
    w.BeginObject().Key("lhsync").Str("2.0.0").Key("headset").BeginObject();
    w.Key("model").Str(m.rig.model).Key("id").Str("00000000").Key("firmware").Str("").Key("part").Str("");
    w.EndObject().Key("streamer").Str("sim").Key("lighthouse").Str("sim").Key("settings").BeginObject().EndObject();
    WriteEngineConfig(w, cfg);
    w.EndObject();
    recorder.SetMeta(kT0, w.str());
    if (!recorder.Open(options.out_path, error)) return false;
    engine.SetRecorder(&recorder);
    sink.recorder = &recorder;
  }
  engine.SetStreamer("sim");
  // Gravity filter of the IMU devices, fed as the service feeds it.
  std::unique_ptr<GravityFilter> gravity;
  auto serial_of = [](int device) { return Fmt("LHR-%08d", device); };
  auto source_of = [](int device) { return Fmt("RX-%08d", device); };
  if (!sc.imu.empty()) {
    gravity.reset(new GravityFilter("", &sink));
    if (!options.out_path.empty())
      gravity->SetRecord([&recorder](double t, const std::string &line) { recorder.Write(t, line); });
    gravity->SetCalibration([&](const std::string &serial, const std::string &, ImuCalibration *out) {
      for (const ImuSpec &u : sc.imu) {
        if (serial_of(u.device) != serial) continue;
        if (!u.calibrated) return false;
        out->head_imu = Rodrigues(u.head_imu_rot_deg * (1 / kDeg));
        out->r_head = u.r_head_m;
        out->bias = u.cal_bias_mps2;
        out->scale = u.cal_scale;
        return true;
      }
      return false;
    });
    for (const ImuSpec &u : sc.imu) gravity->SetDevice(u.device, serial_of(u.device), source_of(u.device));
  }
  Rng r_imu(sc.seed, "imu");
  std::vector<long> imu_n(sc.imu.size(), 0);
  std::vector<double> imu_last(sc.imu.size(), 0.0);
  long devpose_n = 0;
  mt.has_tilt = !sc.imu.empty() || sc.alignment.tilt_deg != 0;
  mt.has_clock = z.rtt_stall_share > 0;
  EngineCore *core = EngineProbe::Last();
  std::string err;
  if (!engine.SetRig(m.rig_text, &err)) {
    if (error) *error = "engine rejects the rig: " + err;
    return false;
  }

  std::vector<Ev> heap;
  uint64_t seq = 0;
  auto push = [&](Ev &&e) {
    e.seq = seq++;
    heap.push_back(std::move(e));
    std::push_heap(heap.begin(), heap.end(), EvLater());
  };

  // Generator state.
  long pose_n = 0, ping_n = 0, tick_n = 1;
  std::vector<long> body_n(sc.worn.size(), 0);
  struct CamGen {
    long n;
    unsigned seq = 0;
  };
  std::vector<CamGen> cg;
  double P = m.short_period / (1 + z.clock_drift_ppm * 1e-6);
  for (size_t i = 0; i < m.cams.size(); i++) cg.push_back({(long)std::floor(-m.cam_phase[i] / P), 0});
  bool have_last_pose = false;
  Quat last_q;
  V3 last_p;
  const double pose_dt = 1 / z.host_rate_hz, ping_dt = 1 / z.ping_rate_hz;

  auto generate = [&](double t1) {
    for (; pose_n * pose_dt < t1; pose_n++) {
      double s = pose_n * pose_dt;
      if (m.InBreak(s)) continue;
      Ev e;
      e.kind = Ev::Pose;
      e.t = s;
      if (m.InFreeze(s) && have_last_pose) {
        e.q = last_q;
        e.p = last_p;
      } else {
        double ts = s + z.pose_delay_s + m.r_delay.Normal(z.pose_delay_sd_s);
        HeadPose h = Impl::ToPose(m.AnglesAt(ts));
        V3 rv{m.r_pose.Normal(z.pose_sd_deg), m.r_pose.Normal(z.pose_sd_deg), m.r_pose.Normal(z.pose_sd_deg)};
        V3 dp{m.r_pose.Normal(z.pose_sd_m), m.r_pose.Normal(z.pose_sd_m), m.r_pose.Normal(z.pose_sd_m)};
        Sim3 J = m.MoveAt(s);
        M3 R = J.R * h.R * Rodrigues(rv * (1 / kDeg));
        e.p = J.Apply(h.p) + dp;
        e.q = ToQuat(R);
        last_q = e.q;
        last_p = e.p;
        have_last_pose = true;
      }
      push(std::move(e));
    }
    for (size_t i = 0; i < m.cams.size(); i++) {
      CamGen &g = cg[i];
      for (;; g.n++) {
        double te = m.cam_phase[i] + g.n * P;
        if (te - P / 4 >= t1) break;
        if (te - P / 4 < 0) continue;
        double times[3] = {te - P / 4, te, te + P / 4};
        for (int j = 0; j < 3; j++) {
          bool is_short = j == 1;
          if (!is_short && !m.long_frames) continue;
          double tf = times[j];
          if (m.InBreak(tf) || tf >= sc.duration_s) continue;
          Ev e;
          e.kind = Ev::Frame;
          if (is_short) {
            e.frame = m.ShortFrame(m.cams[i], tf, g.seq);
          } else {
            e.frame.cam = m.cams[i];
            e.frame.seq = g.seq;
            e.frame.mean10 = (int)std::lround(z.long_mean10 * (1 + m.r_mean.Uniform(-0.02, 0.02)));
            e.frame.nblobs = -1;
          }
          g.seq++;
          m.FrameTiming(tf, e.frame.t_us, e.t);
          push(std::move(e));
        }
      }
    }
    for (; ping_n * ping_dt < t1; ping_n++) {
      double s = ping_n * ping_dt;
      double d1 = z.rtt_min_s / 2 + m.r_clock.Exponential(z.rtt_jitter_s);
      double d2 = z.rtt_min_s / 2 + m.r_clock.Exponential(z.rtt_jitter_s);
      if (z.rtt_stall_share > 0 && m.r_clock.Uniform() < z.rtt_stall_share) {
        double stall = m.r_clock.Uniform(0.5, 1.5) * z.rtt_stall_s;
        (m.r_clock.Uniform() < 0.5 ? d1 : d2) += stall;
      }
      Ev e;
      e.kind = Ev::Ping;
      e.t = s + d1 + d2;
      e.a = kT0 + s;
      e.b = kT0 + s + d1 + d2;
      e.c = m.Hs(s + d1);
      push(std::move(e));
    }
    for (size_t i = 0; i < sc.worn.size(); i++) {
      const WornSpec &w = sc.worn[i];
      for (; body_n[i] / w.rate_hz < t1; body_n[i]++) {
        double s = body_n[i] / w.rate_hz;
        if (s < w.from_s || s >= w.to_s) continue;
        Angles a = m.AnglesAt(s);
        V3 pw = a.p + Ry(a.yaw / kDeg) * w.offset_m;
        V3 noise{m.r_worn.Normal(w.noise_m), m.r_worn.Normal(w.noise_m), m.r_worn.Normal(w.noise_m)};
        Ev e;
        e.kind = Ev::Body;
        e.t = s;
        e.dev = w.device;
        e.p = m.WorldToRaw(s).Apply(m.DeviceError(pw).Apply(pw)) + noise;
        push(std::move(e));
      }
    }
    for (size_t i = 0; i < sc.imu.size(); i++) {
      for (; imu_n[i] / sc.imu[i].rate_hz < t1; imu_n[i]++) {
        double s = imu_n[i] / sc.imu[i].rate_hz;
        Ev e;
        e.kind = Ev::Imu;
        e.dev = (int)i;
        e.imu = m.MakeImu(i, s, r_imu);
        e.imu.arrival = std::max(e.imu.arrival, imu_last[i]);  // a receiver delivers its samples in order
        imu_last[i] = e.imu.arrival;
        e.t = e.imu.arrival - kT0;
        push(std::move(e));
      }
    }
    if (!sc.imu.empty()) {
      for (; devpose_n * pose_dt < t1; devpose_n++) {
        double s = devpose_n * pose_dt;
        for (const ImuSpec &u : sc.imu) {
          V3 p;
          M3 R;
          m.DeviceWorld(u, s, p, R);
          Ev e;
          e.kind = Ev::DevPose;
          e.t = s;
          e.dev = u.device;
          const Sim3 to_raw = m.WorldToRaw(s);
          e.p = to_raw.Apply(p);
          e.q = ToQuat(to_raw.R * R);
          push(std::move(e));
        }
      }
    }
    for (; tick_n * kTick < t1 && tick_n * kTick <= sc.duration_s + 1e-9; tick_n++) {
      Ev e;
      e.kind = Ev::Tick;
      e.t = tick_n * kTick;
      push(std::move(e));
    }
  };

  // Ground truth and metrics.
  size_t next_cmd = 0;
  long xf_ticks = 0;
  FILE *digest = options.digest_path.empty() ? nullptr : fopen(options.digest_path.c_str(), "w");
  if (!options.digest_path.empty() && !digest) {
    if (error) *error = "cannot write " + options.digest_path;
    return false;
  }
  engine.SetDigest(digest);
  FILE *xf = options.xf_path.empty() ? nullptr : fopen(options.xf_path.c_str(), "w");
  if (!options.xf_path.empty() && !xf) {
    if (error) *error = "cannot write " + options.xf_path;
    return false;
  }
  std::string last_snap_key;
  double first_lock = NAN, last_move = -1, max_err = NAN;
  mt.has_space_move = !m.moves.empty();
  EngineStatus st;
  auto tick = [&](double t) {
    StationSnapshot snap = m.SnapshotAt(t);
    Impl::SourceState ss = m.SourceAt(t);
    std::string key = std::to_string(ss.draw) + "/" + std::to_string(ss.epoch) + "/" + (ss.settled ? "1" : "0") + "/" +
                      ss.room + "/" + std::to_string(m.MovesAt(t));
    if (key != last_snap_key) {
      engine.SetStations(snap);
      last_snap_key = key;
    }
    double pc = kT0 + t;
    long k = (long)std::lround(t / kTick);
    if (gravity && k % (long)std::lround(kGravityProcess / kTick) == 0) gravity->Process(pc);
    if (gravity && k % (long)std::lround(kGravityStep / kTick) == 0) {
      GravityRef ref;
      ref.ok = engine.GravityFrame(ref.C, ref.turn, ref.key);
      bool on = false;
      M3 tilt;
      if (gravity->Step(pc, ref, on, tilt)) engine.SetGravity(on, tilt);
    }
    while (next_cmd < sc.commands.size() && sc.commands[next_cmd].t_s <= t) {
      const std::string &c = sc.commands[next_cmd++].command;
      if (c == "realign") engine.Realign();
      else if (c == "reset_room") engine.ResetRoom();
      else engine.SetPaused(c == "pause");
    }
    Transform x = engine.Tick(pc);
    if (xf && x.active && xf_ticks++ % 5 == 0)
      fprintf(xf, "%lld %.7f %.7f %.7f %.7f %.5f %.5f %.5f\n", (long long)(pc * 1e9), x.q.w, x.q.x, x.q.y, x.q.z,
              x.t.x, x.t.y, x.t.z);
    st = engine.GetStatus(pc);
    mt.ticks++;
    for (const Impl::Move &mv : m.moves)
      if (mv.t <= t) last_move = mv.t;
    if (st.locked && std::isnan(first_lock)) first_lock = t;
    double ecm = NAN, edeg = NAN;
    if (x.active) {
      Sim3 A = m.TrueAlignment(t);
      Sim3 Ai = A.Inverse();
      HeadPose h = Impl::ToPose(m.AnglesAt(t));
      V3 head = m.MoveAt(t).Apply(h.p);
      M3 XR = ToM3(x.q);
      const V3 dirs[4] = {{1, 0, 0}, {-1, 0, 0}, {0, 0, 1}, {0, 0, -1}};
      double e = 0;
      for (const V3 &d : dirs) {
        V3 P = head + d * kErrPointM;
        V3 raw = Ai.Apply(P);
        V3 pe = XR * raw + x.t;
        e = std::max(e, norm(pe - P));
      }
      ecm = e * 100;
      edeg = RotDeg(XR * T(A.R));
      if (ecm > kOffCm) mt.off_10cm_s += kTick;
      if (!std::isnan(first_lock) && !(ecm <= max_err)) max_err = ecm;
      if (last_move >= 0 && std::isnan(mt.recover_s) && ecm <= kRecoverCm) mt.recover_s = t - last_move;
    }
    double tilt = x.active ? m.TiltError(x, t) : NAN;
    double mapped = 0;
    if (mt.has_clock && core && t >= kClockSkip && EngineProbe::Clock(*core).Map(m.Hs(t), mapped)) {
      double ems = std::fabs(mapped - pc) * 1e3;
      if (!(ems <= mt.clock_error_max_ms)) mt.clock_error_max_ms = ems;
      if (ems > 1.0) mt.clock_over_1ms_s += kTick;
    }
    if (std::fabs(t - 60.0) < kTick / 2) {
      mt.error_60s_cm = ecm;
      mt.error_60s_deg = edeg;
      mt.tilt_error_60s_deg = tilt;
    }
    mt.error_end_cm = ecm;
    mt.error_end_deg = edeg;
    mt.tilt_error_end_deg = tilt;
  };
  double counted_move = -1;  // recover_s counts from the newest move

  auto deliver = [&](double upto) {
    while (!heap.empty() && heap.front().t < upto) {
      std::pop_heap(heap.begin(), heap.end(), EvLater());
      Ev e = std::move(heap.back());
      heap.pop_back();
      double pc = kT0 + e.t;
      switch (e.kind) {
        case Ev::Pose: engine.OnHeadPose(pc, e.q, e.p); break;
        case Ev::Frame:
          mt.frames++;
          if (e.frame.nblobs > 0) mt.spots += e.frame.nblobs;
          engine.OnCameraFrame(pc, e.frame);
          break;
        case Ev::Ping: engine.OnClockSample(e.a, e.b, e.c); break;
        case Ev::Body: engine.OnBodyPose(e.dev, pc, e.p); break;
        case Ev::Imu: gravity->OnImu(source_of(sc.imu[e.dev].device), e.imu); break;
        case Ev::DevPose: gravity->OnPose(e.dev, pc, e.p, e.q); break;
        case Ev::Tick: {
          for (const Impl::Move &mv : m.moves)
            if (mv.t <= e.t && mv.t > counted_move) {
              counted_move = mv.t;
              mt.recover_s = NAN;
            }
          tick(e.t);
          break;
        }
      }
    }
  };

  const long steps = (long)std::ceil(sc.duration_s / kTick);
  for (long k = 0; k <= steps; k++) {
    double t1 = (k + 1) * kTick;
    generate(t1 + kHorizon);
    deliver(t1);
  }
  deliver(sc.duration_s + 1e-6);

  if (xf) fclose(xf);
  if (digest) {
    engine.SetDigest(nullptr);
    fclose(digest);
  }
  mt.first_lock_s = first_lock;
  mt.max_error_after_lock_cm = max_err;
  mt.state_end = EngineStateName(st.state);
  engine.SetRecorder(nullptr);
  sink.recorder = nullptr;
  recorder.Close();
  if (sink.file) fclose(sink.file);

  if (!options.truth_path.empty()) {
    JsonWriter w(1);
    auto sim3 = [&](const Sim3 &s) {
      w.Key("R").BeginArray();
      for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++) w.Num(s.R.m[i][j]);
      w.EndArray().Key("t_m").BeginArray().Num(s.t.x).Num(s.t.y).Num(s.t.z).EndArray().Key("scale").Num(s.s);
    };
    auto rot = [&](const char *k, const M3 &R) {
      w.Key(k).BeginArray();
      for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++) w.Num(R.m[i][j]);
      w.EndArray();
    };
    auto vec = [&](const char *k, V3 v) { w.Key(k).BeginArray().Num(v.x).Num(v.y).Num(v.z).EndArray(); };
    w.BeginObject().Key("scenario").Str(sc.name).Key("seed").Int((int64_t)sc.seed).Key("t0_pc_s").Num(kT0);
    w.Key("alignment").BeginArray();
    w.BeginObject().Key("t_s").Num(0);
    sim3(m.TrueAlignment(0));
    w.EndObject();
    for (const Impl::Move &mv : m.moves) {
      w.BeginObject().Key("t_s").Num(mv.t);
      sim3(m.TrueAlignment(mv.t));
      w.EndObject();
    }
    w.EndArray().Key("stations").BeginArray();
    for (size_t k = 0; k < sc.stations.size(); k++) {
      w.BeginObject().Key("serial").Str(sc.stations[k].serial);
      vec("world_p_m", sc.stations[k].p_m);
      rot("world_R", m.st_R[k]);
      vec("raw_p_m", m.W2R.Apply(sc.stations[k].p_m));
      rot("raw_R", m.W2R.R * m.st_R[k]);
      w.EndObject();
    }
    w.EndArray().Key("reported").BeginArray();
    std::vector<double> times{0};
    for (const SourceEventSpec &e : sc.source.events) times.push_back(e.t_s);
    if (z.replace_every_s > 0)
      for (double t = z.replace_every_s; t < sc.duration_s; t += z.replace_every_s) times.push_back(t);
    std::sort(times.begin(), times.end());
    times.erase(std::unique(times.begin(), times.end()), times.end());
    for (double t : times) {
      StationSnapshot s = m.SnapshotAt(t);
      w.BeginObject().Key("t_s").Num(t).Key("settled").Bool(s.settled).Key("epoch").Int((int64_t)s.epoch);
      w.Key("stations").BeginArray();
      for (const StationPose &p : s.stations) {
        w.BeginObject().Key("serial").Str(p.serial);
        vec("raw_p_m", p.p);
        rot("raw_R", p.R);
        w.EndObject();
      }
      w.EndArray().EndObject();
    }
    w.EndArray().EndObject();
    FILE *f = fopen(options.truth_path.c_str(), "wb");
    if (!f) {
      if (error) *error = "cannot write " + options.truth_path;
      return false;
    }
    std::string text = w.str() + "\n";
    fwrite(text.data(), 1, text.size(), f);
    fclose(f);
  }
  return true;
}

std::string MetricsJson(const std::string &scenario, uint64_t seed, const Metrics &m) {
  // v rounded to 1 / per (per: steps per unit).
  auto r = [](double v, double per) { return std::isnan(v) ? v : std::round(v * per) / per; };
  JsonWriter w(1);
  w.BeginObject().Key("scenario").Str(scenario).Key("seed").Int((int64_t)seed);
  w.Key("first_lock_s").Num(r(m.first_lock_s, 20));
  w.Key("error_60s_cm").Num(r(m.error_60s_cm, 100));
  w.Key("error_60s_deg").Num(r(m.error_60s_deg, 1000));
  w.Key("error_end_cm").Num(r(m.error_end_cm, 100));
  w.Key("error_end_deg").Num(r(m.error_end_deg, 1000));
  w.Key("off_10cm_s").Num(r(m.off_10cm_s, 20));
  w.Key("max_error_after_lock_cm").Num(r(m.max_error_after_lock_cm, 100));
  if (m.has_space_move) w.Key("recover_s").Num(r(m.recover_s, 20));
  if (m.has_tilt) {
    w.Key("tilt_error_60s_deg").Num(r(m.tilt_error_60s_deg, 1000));
    w.Key("tilt_error_end_deg").Num(r(m.tilt_error_end_deg, 1000));
  }
  if (m.has_clock) {
    w.Key("clock_error_max_ms").Num(r(m.clock_error_max_ms, 1000));
    w.Key("clock_over_1ms_s").Num(r(m.clock_over_1ms_s, 20));
  }
  w.Key("state_end").Str(m.state_end);
  w.Key("frames").Int(m.frames).Key("spots").Int(m.spots);
  w.EndObject();
  return w.str();
}

}  // namespace sim
}  // namespace lhsync
