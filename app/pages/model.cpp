#include "app/pages/model.h"

#include "core/util/strings.h"

namespace lhsync {
namespace pages {

namespace {

const JVal *Obj(const JVal &v, const char *k) {
  const JVal *c = v.get(k);
  return (c && c->t == JVal::Obj) ? c : nullptr;
}

std::string S(const JVal *v, const char *k) {
  if (!v) return std::string();
  const JVal *c = v->get(k);
  return (c && c->t == JVal::Str) ? c->s : std::string();
}

double N(const JVal *v, const char *k) {
  if (!v) return kNone;
  const JVal *c = v->get(k);
  return (c && c->t == JVal::Num) ? c->n : kNone;
}

// Fields the engine sends as -1 while it has no value.
double NotNegative(const JVal *v, const char *k) {
  double d = N(v, k);
  return d < 0 ? kNone : d;
}

// Fields the engine sends as 0 while it has no value.
double Positive(const JVal *v, const char *k) {
  double d = N(v, k);
  return d > 0 ? d : kNone;
}

int I(const JVal *v, const char *k, int def) {
  double d = N(v, k);
  return Has(d) ? (int)d : def;
}

bool B(const JVal *v, const char *k, bool def) {
  if (!v) return def;
  const JVal *c = v->get(k);
  return (c && c->t == JVal::Bool) ? c->b : def;
}

}  // namespace

StatusModel ParseStatus(const JVal &msg) {
  StatusModel s;
  s.received = true;
  s.state = S(&msg, "state");
  if (const JVal *w = msg.get("warnings"))
    if (w->t == JVal::Arr)
      for (auto &e : w->a)
        if (e.t == JVal::Str) s.warnings.push_back(e.s);

  const JVal *hmd = Obj(msg, "hmd");
  s.hmd_model = S(hmd, "model");
  s.streamer = S(hmd, "streamer");

  const JVal *hs = Obj(msg, "headset");
  s.headset_model = S(hs, "model");
  s.headset_id = S(hs, "id");
  s.headset_address = S(hs, "address");
  s.firmware = S(hs, "firmware");
  s.part_version = S(hs, "part");
  s.part_ships = S(hs, "ships");
  s.part_updatable = B(hs, "updatable", false);
  s.part_update = S(hs, "update");
  s.headset_choice = S(hs, "choice");
  if (hs)
    if (const JVal *c = hs->get("candidates"))
      if (c->t == JVal::Arr)
        for (auto &e : c->a)
          if (e.t == JVal::Obj) s.candidates.push_back(Candidate{S(&e, "model"), S(&e, "id"), S(&e, "address")});

  const JVal *link = Obj(msg, "link");
  s.link_state = S(link, "state");
  s.rtt_ms = Positive(link, "rtt_ms");
  s.cameras_used = I(link, "cameras_used", -1);
  s.camera_fps = N(link, "camera_fps");
  s.spots_per_s = N(link, "spots_per_s");
  s.sightings_per_s = N(link, "sightings_per_s");
  s.frame_age_s = NotNegative(link, "frame_age_s");
  s.head = S(link, "head");
  s.head_s = N(link, "head_s");
  if (link)
    if (const JVal *e = Obj(*link, "error")) {
      s.error_code = S(e, "code");
      s.error_text = S(e, "text");
    }

  const JVal *lh = Obj(msg, "lighthouse");
  s.lighthouse_driver = S(lh, "driver");
  s.settled = B(lh, "settled", false);
  s.stations_listed = I(lh, "stations_listed", -1);
  s.tracked_devices = I(lh, "tracked_devices", -1);
  s.worn_near_head = I(lh, "worn_near_head", -1);

  if (const JVal *st = msg.get("stations"))
    if (st->t == JVal::Arr)
      for (auto &e : st->a) {
        if (e.t != JVal::Obj) continue;
        StationInfo si;
        si.serial = S(&e, "serial");
        si.generation = I(&e, "generation", 0);
        si.channel = I(&e, "channel", 0);
        si.support = N(&e, "support");
        si.seen_s = NotNegative(&e, "seen_s");
        si.distance_m = Positive(&e, "distance_m");
        s.stations.push_back(si);
      }

  const JVal *al = Obj(msg, "alignment");
  s.has_alignment = B(al, "has", false);
  s.locked = B(al, "locked", false);
  s.paused = B(al, "paused", false);
  s.yaw_deg = N(al, "yaw_deg");
  s.median_deg = NotNegative(al, "median_deg");
  s.sightings = N(al, "sightings");
  s.since_s = NotNegative(al, "since_s");
  s.settling_cm = N(al, "settling_cm");
  if (al)
    if (const JVal *t = al->get("t"))
      if (t->t == JVal::Arr) s.t_m = t->nums();

  const JVal *tm = Obj(msg, "timing");
  s.pose_delay_ms = N(tm, "pose_delay_ms");
  s.delay_learned = B(tm, "learned", false);

  const JVal *lv = Obj(msg, "level");
  s.level_source = S(lv, "source");
  s.tilt_deg = N(lv, "tilt_deg");
  s.level_sd_deg = N(lv, "sd_deg");

  if (const JVal *tap = Obj(msg, "tap")) {
    s.has_tap = true;
    s.tap_installed = B(tap, "installed", false);
    s.tap_calls = N(tap, "calls");
    s.tap_hmd_poses = N(tap, "hmd_poses");
    s.tap_lighthouse_poses = N(tap, "lighthouse_poses");
    s.tap_moved = N(tap, "moved");
    s.tap_ns_per_call = N(tap, "ns_per_call");
  }
  if (const JVal *o = Obj(msg, "origin")) {
    s.has_origin = true;
    s.origin_poses_per_s = N(o, "poses_per_s");
    s.origin_offset_writes = N(o, "offset_writes");
  }

  const JVal *rec = Obj(msg, "recording");
  s.recording = B(rec, "on", false);
  s.recording_path = S(rec, "path");

  const JVal *relay = Obj(msg, "relay");
  s.relay_part = S(relay, "part");
  s.relay_capture = B(relay, "capture", false);
  s.relay_error = S(relay, "error");
  s.relay_hands = I(relay, "hands", 0);

  if (const JVal *set = Obj(msg, "settings")) s.settings = *set;
  return s;
}

void PageModel::ApplyMessage(const JVal &msg) {
  if (msg.t != JVal::Obj) return;
  std::string type = S(&msg, "type");
  if (type == "hello") {
    std::string h = S(&msg, "host");
    if (!h.empty()) host = h;
    service_version = S(&msg, "version");
    data_dir = S(&msg, "data_dir");
  } else if (type == "status") {
    status = ParseStatus(msg);
    not_responding = false;
  } else if (type == "event") {
    EventLine e;
    double t = N(&msg, "t");
    e.t = Has(t) ? t : 0;
    e.code = S(&msg, "code");
    e.text = S(&msg, "text");
    events.push_back(e);
    while (events.size() > kMaxEvents) events.pop_front();
    if (e.code == "report.saved" || e.code == "report.failed") {
      report = e.code == "report.saved" ? Report::Saved : Report::Failed;
      const std::string path = S(Obj(msg, "fields"), "path");
      report_file = path.substr(path.find_last_of("/\\") + 1);
    }
  }
}

bool PageModel::ApplyMessage(const std::string &json_line) {
  JVal v;
  if (!JParse(json_line, v) || v.t != JVal::Obj) return false;
  ApplyMessage(v);
  return true;
}

bool PageModel::Setting(const char *key, bool def) const { return B(&status.settings, key, def); }

bool LoadFixture(const std::string &text, PageModel &model) {
  JVal v;
  if (JParse(text, v) && v.t == JVal::Obj) {
    // A bare status object without "type" counts as a status message.
    if (S(&v, "type").empty()) {
      model.status = ParseStatus(v);
    } else {
      model.ApplyMessage(v);
    }
    return true;
  }
  bool any = false;
  for (const std::string &line : Split(text, '\n')) {
    std::string l = Trim(line);
    if (l.empty()) continue;
    if (model.ApplyMessage(l)) any = true;
  }
  return any;
}

}  // namespace pages
}  // namespace lhsync
