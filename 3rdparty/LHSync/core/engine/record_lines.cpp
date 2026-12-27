#include "core/engine/record_lines.h"

#include <cmath>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "core/util/json.h"

namespace lhsync {

namespace {

void Add(std::string &s, double v) {
  s += ' ';
  s += JNumber(v);
}

// Reads one number; advances p. false when none.
bool Num(const char *&p, double &v) {
  char *end = nullptr;
  v = std::strtod(p, &end);
  if (end == p) return false;
  p = end;
  return true;
}

bool Nums(const char *&p, double *v, int n) {
  for (int i = 0; i < n; i++)
    if (!Num(p, v[i])) return false;
  return true;
}

// Reads one word (no spaces); advances p. false when none.
bool Word(const char *&p, std::string &w) {
  while (*p == ' ') p++;
  const char *b = p;
  while (*p && *p != ' ' && *p != '\n' && *p != '\r') p++;
  w.assign(b, p);
  return !w.empty();
}

bool AtEnd(const char *p) {
  while (*p == ' ' || *p == '\n' || *p == '\r') p++;
  return *p == 0;
}

}  // namespace

const char *GenerationName(Generation g) {
  switch (g) {
    case Generation::V1: return "v1";
    case Generation::V2: return "v2";
    default: return "unknown";
  }
}

double StampTime(double t) { return (double)std::llround(t * 1e9) / 1e9; }

std::string PoseLine(const Quat &q, V3 p) {
  std::string s = "P";
  for (double v : {q.w, q.x, q.y, q.z, p.x, p.y, p.z}) Add(s, v);
  return s;
}

bool ParsePoseLine(const char *rest, Quat &q, V3 &p) {
  double v[7];
  if (!Nums(rest, v, 7) || !AtEnd(rest)) return false;
  q = {v[0], v[1], v[2], v[3]};
  p = {v[4], v[5], v[6]};
  return true;
}

std::string BodyLine(int device, V3 raw) {
  std::string s = "B " + std::to_string(device);
  for (double v : {raw.x, raw.y, raw.z}) Add(s, v);
  return s;
}

bool ParseBodyLine(const char *rest, int &device, V3 &raw) {
  double v[4];
  if (!Nums(rest, v, 4) || !AtEnd(rest)) return false;
  device = (int)v[0];
  raw = {v[1], v[2], v[3]};
  return true;
}

std::string ClockLine(double pc_send, double pc_recv, double headset_s) {
  std::string s = "Q";
  for (double v : {pc_send, pc_recv, headset_s}) Add(s, v);
  return s;
}

bool ParseClockLine(const char *rest, double &pc_send, double &pc_recv, double &headset_s) {
  double v[3];
  if (!Nums(rest, v, 3) || !AtEnd(rest)) return false;
  pc_send = v[0];
  pc_recv = v[1];
  headset_s = v[2];
  return true;
}

std::string StationsLine(const StationSnapshot &s) {
  std::string room = s.room.empty() ? "-" : s.room;
  for (char &c : room)
    if (c == ' ') c = '_';
  std::string out = std::string("S ") + StationOriginName(s.origin) + (s.held ? " 1" : " 0") + (s.settled ? " 1 " : " 0 ") +
                    std::to_string((unsigned long long)s.epoch) + " " + room + " " + std::to_string(s.stations.size());
  for (const StationPose &p : s.stations) {
    out += " " + p.serial + " " + std::to_string(p.channel) + " " + GenerationName(p.generation);
    for (double v : {p.p.x, p.p.y, p.p.z}) Add(out, v);
    for (int r = 0; r < 3; r++)
      for (int c = 0; c < 3; c++) Add(out, p.R.m[r][c]);
  }
  return out;
}

bool ParseStationsLine(const char *rest, StationSnapshot &s) {
  StationSnapshot o;
  std::string origin, held, settled, epoch, room, count;
  if (!Word(rest, origin) || !Word(rest, held) || !Word(rest, settled) || !Word(rest, epoch) || !Word(rest, room) ||
      !Word(rest, count))
    return false;
  o.origin = origin == "runtime"     ? StationOrigin::Runtime
             : origin == "openhouse" ? StationOrigin::OpenHouse
                                     : StationOrigin::Other;
  o.held = held == "1";
  o.settled = settled == "1";
  o.epoch = std::strtoull(epoch.c_str(), nullptr, 10);
  if (room != "-") {
    for (char &c : room)
      if (c == '_') c = ' ';
    o.room = room;
  }
  long n = std::strtol(count.c_str(), nullptr, 10);
  if (n < 0 || n > 4096) return false;
  for (long i = 0; i < n; i++) {
    StationPose p;
    std::string ch, gen;
    double v[12];
    if (!Word(rest, p.serial) || !Word(rest, ch) || !Word(rest, gen) || !Nums(rest, v, 12)) return false;
    p.channel = std::atoi(ch.c_str());
    p.generation = gen == "v2" ? Generation::V2 : gen == "v1" ? Generation::V1 : Generation::Unknown;
    p.p = {v[0], v[1], v[2]};
    for (int r = 0; r < 3; r++)
      for (int c = 0; c < 3; c++) p.R.m[r][c] = v[3 + r * 3 + c];
    o.stations.push_back(p);
  }
  if (!AtEnd(rest)) return false;
  s = o;
  return true;
}

std::string TickLine(double t) {
  std::string s = "T";
  Add(s, t);
  return s;
}

bool ParseTickLine(const char *rest, double &t) { return Num(rest, t) && AtEnd(rest); }

std::string GravityCommandLine(bool on, const M3 &tilt) {
  std::string s = on ? "X gravity 1" : "X gravity 0";
  for (int r = 0; r < 3; r++)
    for (int c = 0; c < 3; c++) Add(s, tilt.m[r][c]);
  return s;
}

std::string PauseCommandLine(bool paused) { return paused ? "X pause 1" : "X pause 0"; }

std::string RealignCommandLine() { return "X realign"; }

std::string ResetRoomCommandLine() { return "X reset_room"; }

bool ParseCommandLine(const char *rest, CommandLineData &c) {
  std::string w;
  if (!Word(rest, w)) return false;
  if (w == "realign" || w == "reset_room") {
    c.kind = w == "realign" ? CommandLineData::Realign : CommandLineData::ResetRoom;
    return AtEnd(rest);
  }
  double on;
  if (w == "pause") {
    c.kind = CommandLineData::Pause;
    if (!Num(rest, on) || !AtEnd(rest)) return false;
    c.on = on != 0;
    return true;
  }
  if (w != "gravity") return false;
  c.kind = CommandLineData::Gravity;
  double v[9];
  if (!Num(rest, on) || !Nums(rest, v, 9) || !AtEnd(rest)) return false;
  c.on = on != 0;
  for (int r = 0; r < 3; r++)
    for (int k = 0; k < 3; k++) c.tilt.m[r][k] = v[r * 3 + k];
  return true;
}

void WriteEngineConfig(JsonWriter &w, const Engine::Config &c) {
  w.Key("engine").BeginObject();
  w.Key("learn_timing").Bool(c.learn_timing).Key("arrival_clock").Bool(c.arrival_clock);
  w.Key("learn_grid").Bool(c.learn_grid).Key("per_headset_state").Bool(c.per_headset_state);
  w.EndObject();
}

bool ReadEngineConfig(const JVal &meta, Engine::Config &c) {
  const JVal *e = meta.get("engine");
  if (!e || e->t != JVal::Obj) return false;
  auto flag = [e](const char *key, bool &out) {
    if (const JVal *v = e->get(key); v && v->t == JVal::Bool) out = v->b;
  };
  flag("learn_timing", c.learn_timing);
  flag("arrival_clock", c.arrival_clock);
  flag("learn_grid", c.learn_grid);
  flag("per_headset_state", c.per_headset_state);
  return true;
}

}  // namespace lhsync

