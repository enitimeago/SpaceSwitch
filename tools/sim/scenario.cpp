#include "tools/sim/scenario.h"

#include <cmath>
#include <initializer_list>

namespace lhsync {
namespace sim {

namespace {

struct Reader {
  std::string *error;
  bool ok = true;

  bool Fail(const std::string &what) {
    if (ok && error) *error = what;
    ok = false;
    return false;
  }
  // Every key of v is one of keys.
  bool Keys(const JVal &v, const std::string &where, std::initializer_list<const char *> keys) {
    if (v.t != JVal::Obj) return Fail(where + " is not an object");
    for (auto &kv : v.o) {
      bool known = false;
      for (const char *k : keys) known = known || kv.first == k;
      if (!known) return Fail("unknown key \"" + kv.first + "\" in " + where);
    }
    return ok;
  }
  void Num(const JVal &v, const std::string &where, const char *key, double &out) {
    const JVal *x = v.get(key);
    if (!x) return;
    if (x->t != JVal::Num || !std::isfinite(x->n)) Fail(where + "." + key + " is not a number");
    else out = x->n;
  }
  void Int(const JVal &v, const std::string &where, const char *key, int &out) {
    double d = out;
    Num(v, where, key, d);
    if (d != std::floor(d)) Fail(where + "." + key + " is not an integer");
    else out = (int)d;
  }
  void Bool(const JVal &v, const std::string &where, const char *key, bool &out) {
    const JVal *x = v.get(key);
    if (!x) return;
    if (x->t != JVal::Bool) Fail(where + "." + key + " is not true or false");
    else out = x->b;
  }
  void Str(const JVal &v, const std::string &where, const char *key, std::string &out) {
    const JVal *x = v.get(key);
    if (!x) return;
    if (x->t != JVal::Str) Fail(where + "." + key + " is not a string");
    else out = x->s;
  }
  void Vec(const JVal &v, const std::string &where, const char *key, V3 &out) {
    const JVal *x = v.get(key);
    if (!x) return;
    if (x->t != JVal::Arr || x->a.size() != 3) {
      Fail(where + "." + key + " is not [x, y, z]");
      return;
    }
    for (int i = 0; i < 3; i++) {
      if (x->a[i].t != JVal::Num || !std::isfinite(x->a[i].n)) {
        Fail(where + "." + key + " is not [x, y, z]");
        return;
      }
      out[i] = x->a[i].n;
    }
  }
  const JVal *List(const JVal &v, const std::string &where, const char *key) {
    const JVal *x = v.get(key);
    if (!x) return nullptr;
    if (x->t != JVal::Arr) {
      Fail(where + "." + key + " is not a list");
      return nullptr;
    }
    return x;
  }
  void Require(const JVal &v, const std::string &where, const char *key) {
    if (!v.get(key)) Fail(where + "." + key + " is required");
  }
};

std::string At(const char *list, size_t i) { return std::string(list) + "[" + std::to_string(i) + "]"; }

}  // namespace

bool ParseScenario(const std::string &text, Scenario &s, std::string *error) {
  JVal root;
  int line = 0;
  if (!JParse(text, root, &line)) {
    if (error) *error = "scenario does not parse (line " + std::to_string(line) + ")";
    return false;
  }
  Reader r{error};
  s = Scenario();
  if (!r.Keys(root, "scenario",
              {"name", "rig", "duration_s", "seed", "alignment", "stations", "report_errors", "lamps", "worn", "path",
               "host_events", "raw_moves", "station_moves", "head", "noise", "cadence", "source", "imu", "commands", "comment"}))
    return false;
  r.Require(root, "scenario", "name");
  r.Require(root, "scenario", "rig");
  r.Require(root, "scenario", "stations");
  r.Str(root, "scenario", "name", s.name);
  r.Str(root, "scenario", "rig", s.rig_path);
  r.Num(root, "scenario", "duration_s", s.duration_s);
  double seed = 1;
  r.Num(root, "scenario", "seed", seed);
  s.seed = (uint64_t)seed;
  if (r.ok && !(s.duration_s > 0)) r.Fail("scenario.duration_s is not > 0");

  if (const JVal *a = root.get("alignment")) {
    if (r.Keys(*a, "alignment", {"yaw_deg", "t_m", "scale", "tilt_deg", "tilt_axis_deg"})) {
      r.Num(*a, "alignment", "yaw_deg", s.alignment.yaw_deg);
      r.Vec(*a, "alignment", "t_m", s.alignment.t_m);
      r.Num(*a, "alignment", "scale", s.alignment.scale);
      r.Num(*a, "alignment", "tilt_deg", s.alignment.tilt_deg);
      r.Num(*a, "alignment", "tilt_axis_deg", s.alignment.tilt_axis_deg);
      if (r.ok && !(s.alignment.scale > 0)) r.Fail("alignment.scale is not > 0");
    }
  }

  if (const JVal *l = r.List(root, "scenario", "stations")) {
    for (size_t i = 0; i < l->a.size() && r.ok; i++) {
      const JVal &v = l->a[i];
      std::string w = At("stations", i);
      if (!r.Keys(v, w, {"serial", "p_m", "aim_m", "generation", "channel"})) break;
      StationSpec st;
      r.Require(v, w, "serial");
      r.Require(v, w, "p_m");
      r.Require(v, w, "aim_m");
      r.Str(v, w, "serial", st.serial);
      r.Vec(v, w, "p_m", st.p_m);
      r.Vec(v, w, "aim_m", st.aim_m);
      r.Int(v, w, "generation", st.generation);
      r.Int(v, w, "channel", st.channel);
      if (r.ok && st.generation != 1 && st.generation != 2) r.Fail(w + ".generation is not 1 or 2");
      if (r.ok && (st.channel < 0 || st.channel > 16)) r.Fail(w + ".channel is not in 0..16");
      if (r.ok && norm(st.aim_m - st.p_m) < 1e-6) r.Fail(w + ".aim_m equals p_m");
      for (const StationSpec &o : s.stations)
        if (r.ok && o.serial == st.serial) r.Fail(w + ".serial appears twice");
      s.stations.push_back(st);
    }
    if (r.ok && s.stations.empty()) r.Fail("scenario.stations is empty");
  }

  if (const JVal *l = r.List(root, "scenario", "report_errors")) {
    for (size_t i = 0; i < l->a.size() && r.ok; i++) {
      const JVal &v = l->a[i];
      std::string w = At("report_errors", i);
      if (!r.Keys(v, w, {"stations", "p_m", "rot_deg", "pivot_m", "devices"})) break;
      ReportErrorSpec e;
      const JVal *names = r.List(v, w, "stations");
      if (!names) r.Fail(w + ".stations is required");
      else
        for (const JVal &n : names->a) {
          if (n.t != JVal::Str) {
            r.Fail(w + ".stations holds a value that is not a string");
            break;
          }
          bool known = false;
          for (const StationSpec &st : s.stations) known = known || st.serial == n.s;
          if (!known) r.Fail(w + ".stations names no station: \"" + n.s + "\"");
          e.stations.push_back(n.s);
        }
      r.Vec(v, w, "p_m", e.p_m);
      r.Vec(v, w, "rot_deg", e.rot_deg);
      r.Vec(v, w, "pivot_m", e.pivot_m);
      r.Bool(v, w, "devices", e.devices);
      s.report_errors.push_back(e);
    }
  }

  if (const JVal *l = r.List(root, "scenario", "commands")) {
    for (size_t i = 0; i < l->a.size() && r.ok; i++) {
      const JVal &v = l->a[i];
      std::string w = At("commands", i);
      if (!r.Keys(v, w, {"t_s", "command"})) break;
      CommandSpec c;
      r.Require(v, w, "t_s");
      r.Require(v, w, "command");
      r.Num(v, w, "t_s", c.t_s);
      r.Str(v, w, "command", c.command);
      if (r.ok && c.command != "realign" && c.command != "reset_room" && c.command != "pause" && c.command != "resume")
        r.Fail(w + ".command is not realign, reset_room, pause or resume");
      if (r.ok && !s.commands.empty() && c.t_s < s.commands.back().t_s) r.Fail(w + ".t_s is before the command before it");
      s.commands.push_back(c);
    }
  }

  if (const JVal *l = r.List(root, "scenario", "lamps")) {
    for (size_t i = 0; i < l->a.size() && r.ok; i++) {
      const JVal &v = l->a[i];
      std::string w = At("lamps", i);
      if (!r.Keys(v, w, {"p_m", "area_m2"})) break;
      LampSpec lp;
      r.Require(v, w, "p_m");
      r.Vec(v, w, "p_m", lp.p_m);
      r.Num(v, w, "area_m2", lp.area_m2);
      if (r.ok && !(lp.area_m2 > 0)) r.Fail(w + ".area_m2 is not > 0");
      s.lamps.push_back(lp);
    }
  }

  if (const JVal *l = r.List(root, "scenario", "worn")) {
    for (size_t i = 0; i < l->a.size() && r.ok; i++) {
      const JVal &v = l->a[i];
      std::string w = At("worn", i);
      if (!r.Keys(v, w, {"device", "offset_m", "rate_hz", "noise_m", "from_s", "to_s"})) break;
      WornSpec d;
      r.Int(v, w, "device", d.device);
      r.Vec(v, w, "offset_m", d.offset_m);
      r.Num(v, w, "rate_hz", d.rate_hz);
      r.Num(v, w, "noise_m", d.noise_m);
      r.Num(v, w, "from_s", d.from_s);
      r.Num(v, w, "to_s", d.to_s);
      if (r.ok && !(d.rate_hz > 0)) r.Fail(w + ".rate_hz is not > 0");
      s.worn.push_back(d);
    }
  }

  if (const JVal *l = r.List(root, "scenario", "path")) {
    for (size_t i = 0; i < l->a.size() && r.ok; i++) {
      const JVal &v = l->a[i];
      std::string w = At("path", i);
      if (!r.Keys(v, w, {"kind", "duration_s", "turn_deg", "rate_dps", "to_center_m", "speed_mps"})) break;
      SegmentSpec g;
      std::string kind;
      r.Require(v, w, "kind");
      r.Str(v, w, "kind", kind);
      if (kind == "wander") g.kind = SegmentSpec::Wander;
      else if (kind == "still") g.kind = SegmentSpec::Still;
      else if (kind == "turn") g.kind = SegmentSpec::Turn;
      else if (kind == "walk") g.kind = SegmentSpec::Walk;
      else if (r.ok) r.Fail(w + ".kind is not wander, still, turn or walk");
      r.Num(v, w, "duration_s", g.duration_s);
      r.Num(v, w, "turn_deg", g.turn_deg);
      r.Num(v, w, "rate_dps", g.rate_dps);
      r.Num(v, w, "speed_mps", g.speed_mps);
      if (const JVal *c = v.get("to_center_m")) {
        if (c->t != JVal::Arr || c->a.size() != 2 || c->a[0].t != JVal::Num || c->a[1].t != JVal::Num)
          r.Fail(w + ".to_center_m is not [x, z]");
        else {
          g.to_center_m[0] = c->a[0].n;
          g.to_center_m[1] = c->a[1].n;
        }
      }
      if (r.ok && g.kind == SegmentSpec::Walk) {
        if (!v.get("to_center_m")) r.Fail(w + ".to_center_m is required");
        else if (!(g.speed_mps > 0)) r.Fail(w + ".speed_mps is not > 0");
      } else if (r.ok && g.kind == SegmentSpec::Turn) {
        if (!(g.rate_dps > 0)) r.Fail(w + ".rate_dps is not > 0");
        g.duration_s = std::fabs(g.turn_deg) / g.rate_dps + 0.5;
      } else if (r.ok && !(g.duration_s > 0)) {
        r.Fail(w + ".duration_s is not > 0");
      }
      s.path.push_back(g);
    }
  }

  if (const JVal *l = r.List(root, "scenario", "host_events")) {
    for (size_t i = 0; i < l->a.size() && r.ok; i++) {
      const JVal &v = l->a[i];
      std::string w = At("host_events", i);
      if (!r.Keys(v, w, {"kind", "t_s", "duration_s", "yaw_deg", "t_m"})) break;
      HostEventSpec e;
      std::string kind;
      r.Require(v, w, "kind");
      r.Require(v, w, "t_s");
      r.Str(v, w, "kind", kind);
      if (kind == "freeze") e.kind = HostEventSpec::Freeze;
      else if (kind == "break") e.kind = HostEventSpec::Break;
      else if (kind == "recenter") e.kind = HostEventSpec::Recenter;
      else if (kind == "drift") e.kind = HostEventSpec::Drift;
      else if (r.ok) r.Fail(w + ".kind is not freeze, break, recenter or drift");
      r.Num(v, w, "t_s", e.t_s);
      r.Num(v, w, "duration_s", e.duration_s);
      r.Num(v, w, "yaw_deg", e.yaw_deg);
      r.Vec(v, w, "t_m", e.t_m);
      if (r.ok && e.kind != HostEventSpec::Recenter && !(e.duration_s > 0)) r.Fail(w + ".duration_s is not > 0");
      if (r.ok && !s.host_events.empty() && e.t_s < s.host_events.back().t_s) r.Fail(w + ".t_s is before the event before it");
      s.host_events.push_back(e);
    }
  }

  if (const JVal *l = r.List(root, "scenario", "raw_moves")) {
    for (size_t i = 0; i < l->a.size() && r.ok; i++) {
      const JVal &v = l->a[i];
      std::string w = At("raw_moves", i);
      if (!r.Keys(v, w, {"t_s", "yaw_deg", "tilt_deg", "tilt_axis_deg", "t_m"})) break;
      RawMoveSpec e;
      r.Require(v, w, "t_s");
      r.Num(v, w, "t_s", e.t_s);
      r.Num(v, w, "yaw_deg", e.yaw_deg);
      r.Num(v, w, "tilt_deg", e.tilt_deg);
      r.Num(v, w, "tilt_axis_deg", e.tilt_axis_deg);
      r.Vec(v, w, "t_m", e.t_m);
      if (r.ok && !s.raw_moves.empty() && e.t_s < s.raw_moves.back().t_s) r.Fail(w + ".t_s is before the move before it");
      s.raw_moves.push_back(e);
    }
  }

  if (const JVal *l = r.List(root, "scenario", "station_moves")) {
    for (size_t i = 0; i < l->a.size() && r.ok; i++) {
      const JVal &v = l->a[i];
      std::string w = At("station_moves", i);
      if (!r.Keys(v, w, {"t_s", "station", "by_m"})) break;
      StationMoveSpec e;
      for (const char *k : {"t_s", "station", "by_m"}) r.Require(v, w, k);
      r.Num(v, w, "t_s", e.t_s);
      r.Str(v, w, "station", e.station);
      r.Vec(v, w, "by_m", e.by_m);
      bool known = false;
      for (const StationSpec &st : s.stations) known = known || st.serial == e.station;
      if (r.ok && !known) r.Fail(w + ".station names no station: \"" + e.station + "\"");
      s.station_moves.push_back(e);
    }
  }

  if (const JVal *h = root.get("head")) {
    if (r.Keys(*h, "head",
               {"center_m", "radius_m", "height_m", "spin_dps", "look_deg", "look_period_s", "pitch_deg",
                "pitch_swing_deg"})) {
      if (const JVal *c = h->get("center_m")) {
        if (c->t != JVal::Arr || c->a.size() != 2 || c->a[0].t != JVal::Num || c->a[1].t != JVal::Num)
          r.Fail("head.center_m is not [x, z]");
        else {
          s.head.center_m[0] = c->a[0].n;
          s.head.center_m[1] = c->a[1].n;
        }
      }
      r.Num(*h, "head", "radius_m", s.head.radius_m);
      r.Num(*h, "head", "height_m", s.head.height_m);
      r.Num(*h, "head", "spin_dps", s.head.spin_dps);
      r.Num(*h, "head", "look_deg", s.head.look_deg);
      r.Num(*h, "head", "look_period_s", s.head.look_period_s);
      r.Num(*h, "head", "pitch_deg", s.head.pitch_deg);
      r.Num(*h, "head", "pitch_swing_deg", s.head.pitch_swing_deg);
      if (r.ok && !(s.head.look_period_s > 0)) r.Fail("head.look_period_s is not > 0");
    }
  }

  if (const JVal *n = root.get("noise")) {
    NoiseSpec &z = s.noise;
    if (r.Keys(*n, "noise",
               {"pixel_sd_px", "dot_sr_m", "dot_peak", "pose_sd_m", "pose_sd_deg", "pose_delay_s", "pose_delay_sd_s",
                "host_rate_hz", "clock_offset_s", "clock_drift_ppm", "rtt_min_s", "rtt_jitter_s", "ping_rate_hz",
                "rtt_stall_share", "rtt_stall_s",
                "link_delay_s", "link_jitter_s", "poll_lag_max_s", "frame_time_sd_s", "placement_sd_m",
                "placement_sd_deg", "replace_every_s", "station_fov_deg", "station_range_m", "rotor_visible",
                "sync_flash_area_m2", "sync_flash_share", "dim_blobs", "short_mean10", "long_mean10"})) {
      const char *w = "noise";
      r.Num(*n, w, "pixel_sd_px", z.pixel_sd_px);
      r.Num(*n, w, "dot_sr_m", z.dot_sr_m);
      r.Int(*n, w, "dot_peak", z.dot_peak);
      r.Num(*n, w, "pose_sd_m", z.pose_sd_m);
      r.Num(*n, w, "pose_sd_deg", z.pose_sd_deg);
      r.Num(*n, w, "pose_delay_s", z.pose_delay_s);
      r.Num(*n, w, "pose_delay_sd_s", z.pose_delay_sd_s);
      r.Num(*n, w, "host_rate_hz", z.host_rate_hz);
      r.Num(*n, w, "clock_offset_s", z.clock_offset_s);
      r.Num(*n, w, "clock_drift_ppm", z.clock_drift_ppm);
      r.Num(*n, w, "rtt_min_s", z.rtt_min_s);
      r.Num(*n, w, "rtt_jitter_s", z.rtt_jitter_s);
      r.Num(*n, w, "ping_rate_hz", z.ping_rate_hz);
      r.Num(*n, w, "rtt_stall_share", z.rtt_stall_share);
      r.Num(*n, w, "rtt_stall_s", z.rtt_stall_s);
      r.Num(*n, w, "link_delay_s", z.link_delay_s);
      r.Num(*n, w, "link_jitter_s", z.link_jitter_s);
      r.Num(*n, w, "poll_lag_max_s", z.poll_lag_max_s);
      r.Num(*n, w, "frame_time_sd_s", z.frame_time_sd_s);
      r.Num(*n, w, "placement_sd_m", z.placement_sd_m);
      r.Num(*n, w, "placement_sd_deg", z.placement_sd_deg);
      r.Num(*n, w, "replace_every_s", z.replace_every_s);
      r.Num(*n, w, "station_fov_deg", z.station_fov_deg);
      r.Num(*n, w, "station_range_m", z.station_range_m);
      r.Num(*n, w, "rotor_visible", z.rotor_visible);
      r.Num(*n, w, "sync_flash_area_m2", z.sync_flash_area_m2);
      r.Num(*n, w, "sync_flash_share", z.sync_flash_share);
      r.Int(*n, w, "dim_blobs", z.dim_blobs);
      r.Int(*n, w, "short_mean10", z.short_mean10);
      r.Int(*n, w, "long_mean10", z.long_mean10);
      if (r.ok && !(z.host_rate_hz > 0)) r.Fail("noise.host_rate_hz is not > 0");
      if (r.ok && !(z.ping_rate_hz > 0)) r.Fail("noise.ping_rate_hz is not > 0");
      if (r.ok && (z.rtt_stall_share < 0 || z.rtt_stall_share > 1)) r.Fail("noise.rtt_stall_share is not in 0..1");
      if (r.ok && z.rtt_stall_s < 0) r.Fail("noise.rtt_stall_s is negative");
      if (r.ok && (z.rotor_visible < 0 || z.rotor_visible > 1)) r.Fail("noise.rotor_visible is not in 0..1");
      if (r.ok && (z.sync_flash_share < 0 || z.sync_flash_share > 1)) r.Fail("noise.sync_flash_share is not in 0..1");
      if (r.ok && (z.dot_peak < 0 || z.dot_peak > 255)) r.Fail("noise.dot_peak is not in 0..255");
      if (r.ok && z.poll_lag_max_s < 0) r.Fail("noise.poll_lag_max_s is negative");
    }
  }

  if (const JVal *c = root.get("cadence")) {
    if (r.Keys(*c, "cadence", {"short_period_s", "long_frames"})) {
      r.Num(*c, "cadence", "short_period_s", s.cadence.short_period_s);
      bool longs = false;
      if (c->get("long_frames")) {
        r.Bool(*c, "cadence", "long_frames", longs);
        s.cadence.long_frames = longs ? 1 : 0;
      }
      if (r.ok && s.cadence.short_period_s < 0) r.Fail("cadence.short_period_s is negative");
    }
  }

  if (const JVal *src = root.get("source")) {
    if (r.Keys(*src, "source", {"origin", "held", "settled", "room", "events"})) {
      r.Str(*src, "source", "origin", s.source.origin);
      r.Bool(*src, "source", "held", s.source.held);
      r.Bool(*src, "source", "settled", s.source.settled);
      r.Str(*src, "source", "room", s.source.room);
      if (r.ok && s.source.origin != "runtime" && s.source.origin != "openhouse" && s.source.origin != "other")
        r.Fail("source.origin is not runtime, openhouse or other");
      if (const JVal *l = r.List(*src, "source", "events")) {
        for (size_t i = 0; i < l->a.size() && r.ok; i++) {
          const JVal &v = l->a[i];
          std::string w = At("source.events", i);
          if (!r.Keys(v, w, {"t_s", "settled", "epoch", "room", "redraw"})) break;
          SourceEventSpec e;
          r.Require(v, w, "t_s");
          r.Num(v, w, "t_s", e.t_s);
          if (v.get("settled")) {
            bool b = false;
            r.Bool(v, w, "settled", b);
            e.settled = b ? 1 : 0;
          }
          if (v.get("epoch")) {
            int ep = 0;
            r.Int(v, w, "epoch", ep);
            if (r.ok && ep < 0) r.Fail(w + ".epoch is negative");
            e.epoch = ep;
          }
          if (v.get("room")) {
            e.has_room = true;
            r.Str(v, w, "room", e.room);
          }
          r.Bool(v, w, "redraw", e.redraw);
          if (r.ok && !s.source.events.empty() && e.t_s < s.source.events.back().t_s)
            r.Fail(w + ".t_s is before the event before it");
          s.source.events.push_back(e);
        }
      }
    }
  }
  if (const JVal *l = r.List(root, "scenario", "imu")) {
    for (size_t i = 0; i < l->a.size() && r.ok; i++) {
      const JVal &v = l->a[i];
      std::string w = At("imu", i);
      if (!r.Keys(v, w,
                  {"device", "rate_hz", "acc_noise_mps2", "gyro_noise_dps", "acc_offset_mps2", "gyro_bias_dps",
                   "counts_per_g", "gyro_counts_per_dps", "clock_drift_ppm", "read_delay_s", "read_jitter_s",
                   "mount_rot_deg", "sway_deg", "sway_period_s", "cal_bias_mps2", "cal_scale", "head_imu_rot_deg",
                   "r_head_m", "calibrated"}))
        break;
      ImuSpec m;
      r.Require(v, w, "device");
      r.Int(v, w, "device", m.device);
      r.Num(v, w, "rate_hz", m.rate_hz);
      r.Num(v, w, "acc_noise_mps2", m.acc_noise_mps2);
      r.Num(v, w, "gyro_noise_dps", m.gyro_noise_dps);
      r.Vec(v, w, "acc_offset_mps2", m.acc_offset_mps2);
      r.Vec(v, w, "gyro_bias_dps", m.gyro_bias_dps);
      r.Num(v, w, "counts_per_g", m.counts_per_g);
      r.Num(v, w, "gyro_counts_per_dps", m.gyro_counts_per_dps);
      r.Num(v, w, "clock_drift_ppm", m.clock_drift_ppm);
      r.Num(v, w, "read_delay_s", m.read_delay_s);
      r.Num(v, w, "read_jitter_s", m.read_jitter_s);
      r.Vec(v, w, "mount_rot_deg", m.mount_rot_deg);
      r.Num(v, w, "sway_deg", m.sway_deg);
      r.Num(v, w, "sway_period_s", m.sway_period_s);
      if (r.ok && !(m.sway_period_s > 0)) r.Fail(w + ".sway_period_s is not > 0");
      r.Vec(v, w, "cal_bias_mps2", m.cal_bias_mps2);
      r.Vec(v, w, "cal_scale", m.cal_scale);
      r.Vec(v, w, "head_imu_rot_deg", m.head_imu_rot_deg);
      r.Vec(v, w, "r_head_m", m.r_head_m);
      r.Bool(v, w, "calibrated", m.calibrated);
      bool worn = false;
      for (const WornSpec &d : s.worn) worn = worn || d.device == m.device;
      if (r.ok && !worn) r.Fail(w + ".device is not a device of worn");
      if (r.ok && !(m.rate_hz > 0)) r.Fail(w + ".rate_hz is not > 0");
      if (r.ok && !(m.counts_per_g > 0 && m.gyro_counts_per_dps > 0)) r.Fail(w + ": counts per unit are not > 0");
      if (r.ok && !(m.cal_scale.x > 0 && m.cal_scale.y > 0 && m.cal_scale.z > 0)) r.Fail(w + ".cal_scale is not > 0");
      for (const ImuSpec &o : s.imu)
        if (r.ok && o.device == m.device) r.Fail(w + ".device appears twice");
      s.imu.push_back(m);
    }
  }
  return r.ok;
}

}  // namespace sim
}  // namespace lhsync
