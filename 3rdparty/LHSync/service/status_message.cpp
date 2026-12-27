#include "service/status_message.h"

#include "core/util/device_id.h"
#include "core/util/json.h"
#include "platform/net.h"

namespace lhsync {

namespace {

std::string Address(const std::string &endpoint, bool for_file) {
  if (!for_file || endpoint.empty()) return endpoint;
  std::string host;
  int port = 0;
  if (!SplitEndpoint(endpoint, 0, &host, &port)) return "<host>";
  std::string shown = platform::LogAddress(host);
  return port ? shown + ":" + std::to_string(port) : shown;
}

int GenerationNumber(Generation g) { return g == Generation::V1 ? 1 : g == Generation::V2 ? 2 : 0; }

}  // namespace

std::string StatusJson(const StatusInput &in, bool for_file) {
  const EngineStatus &e = in.engine;
  const LinkStatus &l = in.link;
  bool connected = l.state == LinkState::Connected || l.state == LinkState::Connecting;
  JsonWriter w;
  w.BeginObject();
  w.Key("type").Str("status").Key("t").Num(in.t).Key("state").Str(in.state);
  w.Key("warnings").BeginArray();
  for (const std::string &s : in.warnings) w.Str(s);
  w.EndArray();

  w.Key("hmd").BeginObject().Key("model").Str(in.hmd.model).Key("streamer").Str(in.hmd.streamer).EndObject();

  w.Key("headset").BeginObject();
  w.Key("model").Str(connected ? l.model : "");
  w.Key("id").Str(connected ? l.id : "");
  w.Key("address").Str(connected ? Address(l.address, for_file) : "");
  w.Key("firmware").Str(connected ? l.firmware : "");
  w.Key("part").Str(connected ? l.part : "");
  w.Key("ships").Str(connected ? in.ships : "");
  w.Key("updatable").Bool(connected && l.can_update);
  w.Key("update").Str(l.update);
  w.Key("picked_by").Str(connected ? l.picked_by : "");
  w.Key("choice").Str(l.choice);
  w.Key("candidates").BeginArray();
  for (const HeadsetCandidate &c : l.candidates) {
    w.BeginObject();
    w.Key("model").Str(c.model).Key("id").Str(c.id);
    w.Key("address").Str(Address(EndpointText(c.address, c.port, in.default_tcp_port), for_file));
    w.Key("picked_by").Str(c.picked_by);
    w.EndObject();
  }
  w.EndArray().EndObject();

  w.Key("link").BeginObject();
  w.Key("state").Str(LinkStateName(l.state));
  w.Key("rtt_ms").Num(e.rtt_ms).Key("cameras_used").Int(e.cameras_used).Key("camera_fps").Num(e.camera_fps);
  w.Key("spots_per_s").Num(e.spots_per_s).Key("sightings_per_s").Num(e.sightings_per_s);
  w.Key("frame_age_s").Num(e.frame_age_s).Key("head").Str(HeadMotionName(e.head)).Key("head_s").Num(e.head_s);
  if (connected && !l.error_code.empty())
    w.Key("error").BeginObject().Key("code").Str(l.error_code).Key("text").Str(l.error_text).EndObject();
  w.EndObject();

  w.Key("lighthouse").BeginObject();
  w.Key("driver").Str(in.lighthouse_driver).Key("settled").Bool(e.settled);
  w.Key("stations_listed").Int(e.stations_listed);
  w.Key("tracked_devices").Int(e.tracked_devices).Key("worn_near_head").Int(e.worn_near_head);
  w.EndObject();

  w.Key("stations").BeginArray();
  for (const StationStatus &s : e.stations) {
    std::string serial = s.serial;
    if (!for_file) {
      auto it = in.serial_of.find(s.serial);
      if (it != in.serial_of.end()) serial = it->second;
    }
    w.BeginObject();
    w.Key("serial").Str(serial).Key("generation").Int(GenerationNumber(s.generation)).Key("channel").Int(s.channel);
    w.Key("support").Int(s.support).Key("seen_s").Num(s.seen_s).Key("distance_m").Num(s.distance_m);
    w.EndObject();
  }
  w.EndArray();

  w.Key("alignment").BeginObject();
  w.Key("has").Bool(e.has).Key("locked").Bool(e.locked).Key("paused").Bool(e.paused).Key("yaw_deg").Num(e.yaw_deg);
  w.Key("t").BeginArray().Num(e.t.x).Num(e.t.y).Num(e.t.z).EndArray();
  w.Key("median_deg").Num(e.median_deg).Key("sightings").Int(e.sightings).Key("since_s").Num(e.since_s);
  w.Key("settling_cm").Num(e.settling_cm);
  w.EndObject();

  w.Key("timing").BeginObject().Key("pose_delay_ms").Num(e.pose_delay_ms).Key("learned").Bool(e.delay_learned);
  w.EndObject();

  w.Key("level").BeginObject();
  w.Key("source").Str(LevelSourceName(e.level_source)).Key("tilt_deg").Num(e.tilt_deg).Key("sd_deg").Num(e.level_sd_deg);
  w.Key("uncalibrated").BeginArray();
  for (const std::string &s : in.uncalibrated) w.Str(for_file ? DeviceId(s) : s);
  w.EndArray().EndObject();

  if (!in.host_stats.section.empty()) {
    w.Key(in.host_stats.section).BeginObject();
    for (auto &f : in.host_stats.flags) w.Key(f.first).Bool(f.second);
    for (auto &n : in.host_stats.numbers) w.Key(n.first).Num(n.second);
    w.EndObject();
  }

  w.Key("recording").BeginObject().Key("on").Bool(in.recording).Key("path").Str(in.recording_path).EndObject();
  w.Key("relay").BeginObject().Key("part").Str(l.hello ? LinkRelayName(l.relay) : "");
  w.Key("capture").Bool(in.relay_capture).Key("error").Str(in.relay_error).Key("hands").Int(in.relay_hands);
  w.EndObject();
  JVal settings;
  if (JParse(SettingsJson(in.settings), settings)) w.Key("settings").Value(settings);
  w.EndObject();
  return w.str();
}

}  // namespace lhsync
