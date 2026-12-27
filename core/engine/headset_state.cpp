#include "core/engine/headset_state.h"

#include "core/engine/engine_core.h"

#include <cctype>
#include <filesystem>
#include <system_error>
#include <vector>

#include "core/util/files.h"
#include "core/util/json.h"

namespace lhsync {

std::string HeadsetKey(const std::string &model, const std::string &id) {
  std::string name;
  for (char c : model.substr(0, 32)) {
    if (std::isalnum((unsigned char)c)) name += c;
    else if (!name.empty() && name.back() != '-') name += '-';
  }
  while (!name.empty() && name.back() == '-') name.pop_back();
  if (name.empty()) name = "headset";
  return id.empty() ? name : name + "-" + id;
}

std::string HeadsetStatePath(const std::string &data_dir, const std::string &key) {
  if (data_dir.empty()) return "";
  char e = data_dir.back();
  return data_dir + ((e == '\\' || e == '/') ? "" : "/") + "headsets/" + key + "/state.json";
}

StateLoad LoadHeadsetState(const std::string &path, HeadsetState &out, int *error_line) {
  out = HeadsetState();
  std::string text;
  if (path.empty() || !ReadFile(path, text)) return StateLoad::Missing;
  JVal d;
  int line = 1;
  if (!JParse(text, d, &line) || d.t != JVal::Obj) {
    if (error_line) *error_line = line;
    return StateLoad::Invalid;
  }
  if (const JVal *q = d.get("stations"))
    for (auto &kv : q->o) {
      auto v = kv.second.nums();
      if (v.size() >= 3) out.stations[kv.first] = {v[0], v[1], v[2]};
    }
  if (const JVal *a = d.get("alignment")) {
    auto v = a->nums();
    if (v.size() >= 4) out.alignment = {v[0], v[1], v[2], v[3]};
  }
  if (const JVal *t = d.get("pose_delay_s"))
    for (auto &kv : t->o)
      if (kv.second.t == JVal::Num) out.pose_delay_s[kv.first] = kv.second.n;
  return StateLoad::Ok;
}

std::string HeadsetStateText(const HeadsetState &s) {
  JsonWriter w(1);
  w.BeginObject().Key("version").Int(1).Key("stations").BeginObject();
  for (auto &kv : s.stations) w.Key(kv.first).BeginArray().Num(kv.second.x).Num(kv.second.y).Num(kv.second.z).EndArray();
  w.EndObject().Key("alignment").BeginArray();
  for (int i = 0; i < 4; i++) w.Num(s.alignment[i]);
  w.EndArray().Key("pose_delay_s").BeginObject();
  for (auto &kv : s.pose_delay_s) w.Key(kv.first).Num(kv.second);
  w.EndObject().EndObject();
  return w.str() + "\n";
}

bool SaveHeadsetState(const std::string &path, const HeadsetState &s, bool rename_invalid) {
  if (path.empty()) return false;
  std::error_code ec;
  std::filesystem::path p = std::filesystem::u8path(path);
  if (p.has_parent_path()) std::filesystem::create_directories(p.parent_path(), ec);
  if (rename_invalid) RenameInvalid(path);
  return WriteFileAtomic(path, HeadsetStateText(s));
}

// ---------------------------------------------------------------- EngineCore: state.json and the streamer

void EngineCore::LoadState() {
  saved_stations_.clear();
  {
    std::lock_guard<std::mutex> g(st_m_);
    timings_.clear();
  }
  saved_cs_.clear();
  saved_timings_.clear();
  has_saved_ = false;
  seeded_ = true;
  state_invalid_ = false;
  HeadsetState hs;
  int line = 1;
  StateLoad r = LoadHeadsetState(state_path_, hs, &line);
  if (r == StateLoad::Invalid) {
    state_invalid_ = true;
    emit_("file.invalid", {FStr("path", state_name_), FInt("line", line)});
  }
  if (r != StateLoad::Ok) return;
  saved_stations_ = hs.stations;
  {
    std::lock_guard<std::mutex> g(st_m_);
    timings_ = hs.pose_delay_s;
  }
  seeded_ = saved_stations_.empty();
}

void EngineCore::SaveState(const X4 &x, const std::map<std::string, V3> &cs, bool force) {
  if (state_path_.empty()) return;  // the headset is not known yet
  bool moved = force || !has_saved_ || std::fabs(x[0] - saved_x_[0]) * kDeg > 0.01 || cs.size() != saved_cs_.size() ||
               timings_.size() != saved_timings_.size();
  for (int i = 1; i < 4; i++) moved = moved || std::fabs(x[i] - saved_x_[i]) > 0.001;
  for (auto &kv : cs) {
    auto it = saved_cs_.find(kv.first);
    moved = moved || it == saved_cs_.end() || norm(kv.second - it->second) > 0.001;
  }
  for (auto &kv : timings_) {
    auto it = saved_timings_.find(kv.first);
    moved = moved || it == saved_timings_.end() || std::fabs(kv.second - it->second) > 0.0001;
  }
  if (!moved) return;  // under 0.01 deg, 1 mm and 0.1 ms: the file holds it
  saved_x_ = x;
  saved_cs_ = cs;
  saved_timings_ = timings_;
  has_saved_ = true;
  HeadsetState hs;
  M3 R = Ry(x[0]);
  for (auto &kv : cs) hs.stations[kv.first] = R * kv.second + V3{x[1], x[2], x[3]};
  hs.alignment = x;
  hs.pose_delay_s = timings_;
  SaveHeadsetState(state_path_, hs, state_invalid_);
  state_invalid_ = false;
}

void EngineCore::SetStreamer(const std::string &system) {
  std::lock_guard<std::mutex> g(st_m_);
  if (system == streamer_) return;
  streamer_ = system;
  auto it = timings_.find(system);
  if (it != timings_.end() && cfg_.learn_timing) {
    pose_delay_ = it->second;
    timing_learned_ = true;
    emit_("timing.restored", {FStr("streamer", system), FNum("pose_delay_ms", it->second * 1000, 1)});
  }
}

void EngineCore::SetHeadset(const std::string &id, const std::string &model) {
  std::string key = HeadsetKey(model, id);
  std::lock_guard<std::mutex> g(hs_m_);
  hs_pending_ = key;
  hs_new_ = true;
}

// Each headset has its own state.json (headsets/<key>/). A change of headset drops the alignment and the sightings.
void EngineCore::ApplyHeadset() {
  if (!hs_new_.exchange(false)) return;
  std::string key;
  {
    std::lock_guard<std::mutex> g(hs_m_);
    key = hs_pending_;
  }
  if (key == hs_key_) return;  // the same headset reconnected
  const bool first = hs_key_.empty();
  hs_key_ = key;
  state_path_ = HeadsetStatePath(cfg_.dir, key);
  state_name_ = "headsets/" + key + "/state.json";
  LoadState();
  if (!first) ClearAlignment();  // another headset: its sightings and fit start over
  {
    std::lock_guard<std::mutex> g(st_m_);
    ApplyTiming();
  }
  if (!cfg_.dir.empty()) emit_("headset.state", {FStr("headset", key), FInt("stations", (int)saved_stations_.size())});
}

// pose_delay_ of the current streamer from timings_ (st_m_ held); the default when it has none.
void EngineCore::ApplyTiming() {
  auto it = timings_.find(streamer_);
  if (!streamer_.empty() && it != timings_.end() && cfg_.learn_timing) {
    pose_delay_ = it->second;
    timing_learned_ = true;
    emit_("timing.restored", {FStr("streamer", streamer_), FNum("pose_delay_ms", it->second * 1000, 1)});
  } else {
    pose_delay_ = cfg_.arrival_clock ? kPoseDelayArrival : kPoseDelayDefault;
    timing_learned_ = false;
  }
}

}  // namespace lhsync
