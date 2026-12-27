#include "core/engine/settings.h"

#include "core/util/files.h"
#include "core/util/strings.h"

namespace lhsync {

namespace {

const char kFile[] = "settings.json";

struct BoolKey {
  const char *key;
  bool Settings::*field;
};

const BoolKey kBools[] = {
    {"enabled", &Settings::enabled},
    {"level_with_imu", &Settings::level_with_imu},
    {"hide_unplaced", &Settings::hide_unplaced},
    {"record_sessions", &Settings::record_sessions},
    {"show_window_on_start", &Settings::show_window_on_start},
    {"check_updates", &Settings::check_updates},
    {"controller_relay", &Settings::controller_relay},
};

void Invalid(EventSink *events, int line) {
  if (events) events->OnEvent({0, "file.invalid", {FStr("path", kFile), FInt("line", line)}});
}

}  // namespace

std::string SettingsJson(const Settings &s) {
  JsonWriter w;
  w.BeginObject().Key("version").Int(1).Key("enabled").Bool(s.enabled).Key("hosts").BeginArray();
  for (const std::string &h : s.hosts) w.Str(h);
  w.EndArray();
  w.Key("level_with_imu").Bool(s.level_with_imu).Key("hide_unplaced").Bool(s.hide_unplaced);
  w.Key("record_sessions").Bool(s.record_sessions).Key("show_window_on_start").Bool(s.show_window_on_start);
  w.Key("check_updates").Bool(s.check_updates).Key("controller_relay").Bool(s.controller_relay).EndObject();
  return w.str();
}

bool SetSetting(Settings &s, const std::string &key, const JVal &value, std::string *error) {
  for (const BoolKey &b : kBools)
    if (key == b.key) {
      if (value.t != JVal::Bool) {
        if (error) *error = key + " is not true or false";
        return false;
      }
      s.*b.field = value.b;
      return true;
    }
  if (key == "hosts") {
    if (value.t != JVal::Arr) {
      if (error) *error = "hosts is not a list";
      return false;
    }
    std::vector<std::string> hosts;
    for (const JVal &e : value.a) {
      if (e.t != JVal::Str) {
        if (error) *error = "hosts holds a value that is not a string";
        return false;
      }
      hosts.push_back(e.s);
    }
    s.hosts = hosts;
    return true;
  }
  if (error) *error = "unknown setting " + key;
  return false;
}

bool LoadSettings(const std::string &dir, Settings &out, EventSink *events) {
  out = Settings();
  std::string text;
  if (!ReadFile(JoinPath(dir, kFile), text)) return true;
  JVal root;
  int line = 1;
  if (!JParse(text, root, &line)) {
    Invalid(events, line);
    return false;
  }
  if (root.t != JVal::Obj) {
    Invalid(events, 1);
    return false;
  }
  Settings s;
  for (auto &kv : root.o) SetSetting(s, kv.first, kv.second, nullptr);  // keys of the wrong type keep the default
  out = s;
  return true;
}

bool SaveSettings(const std::string &dir, const Settings &s, EventSink *events) {
  std::string path = JoinPath(dir, kFile), text;
  JVal root;
  if (ReadFile(path, text) && (!JParse(text, root) || root.t != JVal::Obj)) RenameInvalid(path);
  bool ok = WriteFileAtomic(path, SettingsJson(s) + "\n");
  if (!ok && events) events->OnEvent(Event{0, "settings.not_saved", {FStr("path", kFile)}});
  return ok;
}

}  // namespace lhsync
