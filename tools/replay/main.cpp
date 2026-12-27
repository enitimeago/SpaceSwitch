// lhsync_replay: runs a recording through the engine on the recording's own clock.
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

#include "core/engine/engine.h"
#include "core/engine/record_lines.h"
#include "core/engine/recorder.h"
#include "core/engine/settings.h"
#include "core/link/protocol.h"
#include "core/rig/registry.h"
#include "core/util/json.h"
#include "core/util/version.h"
#include "tools/replay/gravity_replay.h"
#include "tools/replay/metrics.h"

namespace {

using namespace lhsync;

constexpr double kTickStep = 0.05;    // s between ticks of a format 1 replay
constexpr double kStatusStep = 10.0;  // s of recording between replay.status events
const char kFormat2[] = "LHSYNC-RECORDING 2";

int Usage() {
  fprintf(stderr,
          "usage: lhsync_replay <recording> [--legacy-calib <file>] [--dir <folder>] [--out <file>] [--xf <file>]\n"
          "                     [--events <file>] [--digest <file>] [--record <file>] [--metrics <file>]\n"
          "                     [--learn-timing]\n"
          "       lhsync_replay <recording> --gravity [--out <file>] [--metrics <file>]\n"
          "       lhsync_replay --list-headsets\n");
  return 2;
}

int ListHeadsets() {
  size_t count = 0;
  const HeadsetManifest *m = HeadsetManifests(&count);
  for (size_t i = 0; i < count; i++) {
    JVal v;
    if (!JParse(m[i].json, v)) {
      fprintf(stderr, "%s: headset.json does not parse\n", m[i].id);
      return 1;
    }
    std::string line = m[i].id;
    line += ':';
    const JVal *models = v.get("models");
    bool first = true;
    if (models && models->t == JVal::Arr) {
      for (const JVal &model : models->a) {
        const JVal *name = model.get("name");
        if (!name || name->t != JVal::Str) continue;
        line += first ? " " : ", ";
        line += name->s;
        first = false;
      }
    }
    printf("%s\n", line.c_str());
  }
  return 0;
}

// One line of f without its line break (LF or CR LF); false at the end of the file.
bool ReadLine(FILE *f, std::string &line) {
  line.clear();
  char chunk[1 << 16];
  bool any = false;
  while (std::fgets(chunk, sizeof chunk, f)) {
    any = true;
    size_t n = std::strlen(chunk);
    if (n && chunk[n - 1] == '\n') {
      line.append(chunk, n - 1);
      break;
    }
    line.append(chunk, n);
  }
  if (!line.empty() && line.back() == '\r') line.pop_back();
  return any;
}

int Gravity(const std::string &path, const std::string &outp, const std::string &metricsp) {
  FILE *f = std::fopen(path.c_str(), "rb");
  if (!f) {
    fprintf(stderr, "cannot open %s\n", path.c_str());
    return 1;
  }
  FILE *o = outp.empty() ? stdout : std::fopen(outp.c_str(), "wb");
  if (!o) {
    fprintf(stderr, "cannot open %s\n", outp.c_str());
    std::fclose(f);
    return 1;
  }
  GravityMetrics gm;
  GravityReplayCounts n = ReplayGravity(
      [&](std::string &line) {
        if (!ReadLine(f, line)) return false;
        size_t sp = line.find(' ');
        if (sp != std::string::npos && line.compare(sp, 3, " W ") == 0) gm.OnWindow(atoll(line.c_str()) / 1e9);
        return true;
      },
      [&](const std::string &line) {
        std::fputs(line.c_str(), o);
        std::fputc('\n', o);
        long long ns;
        double tx, tz, sd, g;
        int devs, state;
        if (sscanf(line.c_str(), "%lld I gravity %lf %lf %lf %lf %d %d", &ns, &tx, &tz, &sd, &g, &devs, &state) == 7)
          gm.OnFit(ns / 1e9, tx, tz, state);
      });
  if (!metricsp.empty() && !gm.Write(metricsp)) fprintf(stderr, "cannot write %s\n", metricsp.c_str());
  std::fclose(f);
  if (o != stdout) std::fclose(o);
  fprintf(stderr, "windows %lld malformed %lld fits %lld\n", n.windows, n.malformed, n.fits);
  return 0;
}

// Writes each event as "<t_s> <code> key=value ..." to stdout and to the events file; E lines to the recorder.
class PrintSink : public EventSink {
 public:
  FILE *file = nullptr;
  Recorder *recorder = nullptr;
  ReplayMetrics *metrics = nullptr;
  void OnEvent(const Event &e) override {
    if (metrics) metrics->OnEvent(e);
    Line(Fmt("%.3f ", e.t) + FormatEvent(e));
    if (recorder && recorder->recording()) recorder->Write(e.t, "E " + FormatEvent(e));
  }
  void Line(const std::string &text) {
    printf("%s\n", text.c_str());
    if (file) fprintf(file, "%s\n", text.c_str());
  }
};

struct Replay {
  Engine &engine;
  PrintSink &sink;
  FILE *out = nullptr, *xf = nullptr;
  ReplayMetrics *metrics = nullptr;
  long ticks = 0;
  bool started = false;
  double t0 = 0, tnow = 0, next_status = 0;

  // The first input line: the replay clock starts.
  void Start(double pc) {
    started = true;
    t0 = pc;
    next_status = pc + kStatusStep;
  }

  void Tick(double t) {
    bool step = engine.WillStep(t);
    Transform x = engine.Tick(t);
    if (xf && x.active && ticks++ % 5 == 0)
      fprintf(xf, "%lld %.7f %.7f %.7f %.7f %.5f %.5f %.5f\n", (long long)(t * 1e9), x.q.w, x.q.x, x.q.y, x.q.z,
              x.t.x, x.t.y, x.t.z);
    if (metrics) metrics->OnTick(t, step);
    if (step && out) {
      EngineStatus st = engine.GetStatus(t);
      if (st.has)
        fprintf(out, "%lld %.5f %.5f %.5f %.5f\n", (long long)(t * 1e9), st.yaw_deg, st.t.x, st.t.y, st.t.z);
    }
  }

  void Status(double pc) {
    if (pc < next_status) return;
    next_status += kStatusStep;
    EngineStatus st = engine.GetStatus(pc);
    std::string sts;
    for (auto &e : st.stations) sts += (sts.empty() ? "" : ",") + e.serial + ":" + std::to_string(e.support);
    std::vector<Field> f{FStr("state", EngineStateName(st.state))};
    if (st.has)
      f.insert(f.end(), {FNum("yaw_deg", st.yaw_deg, 3), FNum("tx_cm", st.t.x * 100, 1), FNum("ty_cm", st.t.y * 100, 1),
                         FNum("tz_cm", st.t.z * 100, 1), FInt("sightings", st.sightings),
                         FNum("median_deg", st.median_deg, 3), FNum("pose_delay_ms", st.pose_delay_ms, 1)});
    if (!sts.empty()) f.push_back(FStr("station_support", sts));
    sink.OnEvent({pc, "replay.status", f});
  }
};

// The stations of a format 1 recording; a station with a channel is a 2.0 station.
StationSnapshot Snapshot(const std::map<std::string, std::pair<V3, M3>> &raw, const std::map<std::string, int> &chans) {
  StationSnapshot s;
  for (auto &kv : raw) {
    StationPose p;
    p.serial = kv.first;
    p.p = kv.second.first;
    p.R = kv.second.second;
    auto c = chans.find(kv.first);
    if (c != chans.end()) {
      p.channel = c->second;
      p.generation = Generation::V2;
    }
    s.stations.push_back(p);
  }
  return s;
}

// Splits "<pc_ns> <kind> <rest>"; false for other lines.
bool Split(const std::string &line, double &pc, char &kind, const char *&rest) {
  size_t sp = line.find(' ');
  if (sp == std::string::npos || sp + 3 > line.size() || line[sp + 2] != ' ') return false;
  pc = atoll(line.c_str()) / 1e9;
  kind = line[sp + 1];
  rest = line.c_str() + sp + 3;
  return true;
}

// Format 1: ticks every kTickStep from the first record, after the record that reaches them.
void RunFormat1(FILE *f, Replay &r, const std::function<void(double)> &on_first, long &nl, double start, double stop) {
  std::map<std::string, std::pair<V3, M3>> raw;
  std::map<std::string, int> chans;
  CameraFrame frame;
  double next_tick = 0, first_pc = NAN;
  std::vector<std::string> held;  // S records before start
  std::string line;
  auto station = [&](const char *rest, double pc) {
    char serial[64];
    double v[7];
    int ch = 0;
    int got = sscanf(rest, "%63s %lf %lf %lf %lf %lf %lf %lf %d", serial, &v[0], &v[1], &v[2], &v[3], &v[4], &v[5],
                     &v[6], &ch);
    if (got >= 8) {
      raw[serial] = {V3{v[0], v[1], v[2]}, ToM3(Quat{v[3], v[4], v[5], v[6]})};
      if (got == 9 && ch > 0 && !chans.count(serial)) chans[serial] = ch;
      r.engine.SetStations(Snapshot(raw, chans));
      if (r.metrics) r.metrics->OnStations(pc, raw.size());
    }
  };
  while (ReadLine(f, line)) {
    double pc;
    char kind;
    const char *rest;
    if (!Split(line, pc, kind, rest)) continue;
    if (std::isnan(first_pc)) first_pc = pc;
    if (pc > first_pc + stop) break;
    if (pc < first_pc + start) {
      if (kind == 'S') held.push_back(rest);
      continue;
    }
    if (!r.started) {
      r.Start(pc);
      on_first(pc);
      next_tick = pc;
      for (const std::string &h : held) station(h.c_str(), pc);
      held.clear();
    }
    r.tnow = pc;
    nl++;
    if (kind == 'P') {
      int idx;
      double m[12];
      if (sscanf(rest, "%d %lf %lf %lf %lf %lf %lf %lf %lf %lf %lf %lf %lf", &idx, &m[0], &m[1], &m[2], &m[3], &m[4],
                 &m[5], &m[6], &m[7], &m[8], &m[9], &m[10], &m[11]) == 13 &&
          idx == 0) {
        M3 R;
        for (int i = 0; i < 3; i++)
          for (int c = 0; c < 3; c++) R.m[i][c] = m[i * 4 + c];
        r.engine.OnHeadPose(pc, ToQuat(R), V3{m[3], m[7], m[11]});
      }
    } else if (kind == 'S') {
      station(rest, pc);
    } else if (kind == 'F') {
      if (ParseFrame(line.c_str() + (rest - 2 - line.c_str()), frame)) r.engine.OnCameraFrame(pc, frame);
    } else if (kind == 'B') {
      int dev;
      double v[3];
      if (sscanf(rest, "%d %lf %lf %lf", &dev, &v[0], &v[1], &v[2]) == 4) r.engine.OnBodyPose(dev, pc, V3{v[0], v[1], v[2]});
    } else if (kind == 'Q') {
      double a, b, h;
      if (sscanf(rest, "%lf %lf %lf", &a, &b, &h) == 3) {
        r.engine.OnClockSample(a, b, h);
        if (r.metrics) r.metrics->OnClockSample(h);
      }
    }
    while (pc >= next_tick) {
      r.Tick(next_tick);
      next_tick += kTickStep;
    }
    r.Status(pc);
  }
}

// Format 2: the rig from C records, the streamer from M records, ticks from T lines; E and W lines are skipped.
bool RunFormat2(FILE *f, Replay &r, const std::function<void(double)> &on_first, long &nl) {
  CameraFrame frame;
  std::string line;
  while (ReadLine(f, line)) {
    double pc;
    char kind;
    const char *rest;
    if (!Split(line, pc, kind, rest)) continue;
    nl++;
    if (kind == 'C') {
      long len = std::strtol(rest, nullptr, 10);
      if (len < 0) return false;
      std::string payload((size_t)len, '\0');
      if (len && std::fread(&payload[0], 1, (size_t)len, f) != (size_t)len) return false;
      std::string rest_of_line;
      ReadLine(f, rest_of_line);
      std::string err;
      if (!r.engine.SetRig(payload, &err)) fprintf(stderr, "rig: %s\n", err.c_str());
      continue;
    }
    if (kind == 'M') {
      JVal m;
      if (JParse(rest, m)) {
        if (const JVal *s = m.get("streamer"); s && s->t == JVal::Str) r.engine.SetStreamer(s->s);
        if (const JVal *h = m.get("headset"); h && h->t == JVal::Obj) {
          HeadsetIdentity id;
          if (const JVal *v = h->get("id"); v && v->t == JVal::Str) id.id = v->s;
          if (const JVal *v = h->get("model"); v && v->t == JVal::Str) id.model = v->s;
          if (const JVal *v = h->get("firmware"); v && v->t == JVal::Str) id.firmware = v->s;
          if (const JVal *v = h->get("part"); v && v->t == JVal::Str) id.part = v->s;
          if (!id.model.empty() || !id.id.empty()) r.engine.SetHeadset(id);
        }
      }
      continue;
    }
    if (kind == 'X') {
      CommandLineData c;
      if (!ParseCommandLine(rest, c)) continue;
      if (c.kind == CommandLineData::Gravity) r.engine.SetGravity(c.on, c.tilt);
      else if (c.kind == CommandLineData::Pause) r.engine.SetPaused(c.on);
      else if (c.kind == CommandLineData::Realign) r.engine.Realign();
      else r.engine.ResetRoom();
      continue;
    }
    if (kind != 'P' && kind != 'F' && kind != 'Q' && kind != 'S' && kind != 'B' && kind != 'T') continue;
    // A station snapshot set before the engine's first input has the time stamp 0: it does not start the clock.
    bool unstamped = kind == 'S' && pc == 0 && !r.started;
    if (!r.started && !unstamped) {
      r.Start(pc);
      on_first(pc);
    }
    if (!unstamped) r.tnow = pc;
    Quat q;
    V3 p;
    if (kind == 'P') {
      if (ParsePoseLine(rest, q, p)) r.engine.OnHeadPose(pc, q, p);
    } else if (kind == 'F') {
      if (ParseFrame(rest - 2, frame)) r.engine.OnCameraFrame(pc, frame);
    } else if (kind == 'Q') {
      double a, b, h;
      if (ParseClockLine(rest, a, b, h)) {
        r.engine.OnClockSample(a, b, h);
        if (r.metrics) r.metrics->OnClockSample(h);
      }
    } else if (kind == 'S') {
      StationSnapshot s;
      if (ParseStationsLine(rest, s)) {
        r.engine.SetStations(s);
        if (r.metrics) r.metrics->OnStations(pc, s.stations.size());
      }
    } else if (kind == 'B') {
      int dev;
      if (ParseBodyLine(rest, dev, p)) r.engine.OnBodyPose(dev, pc, p);
    } else if (kind == 'T') {
      double t;
      if (ParseTickLine(rest, t)) r.Tick(t);
    }
    r.Status(pc);
  }
  return true;
}

std::string MetaJson(const std::string &streamer, const Engine::Config &cfg) {
  JsonWriter w;
  w.BeginObject().Key("lhsync").Str(LHSYNC_VERSION).Key("headset").BeginObject();
  w.Key("model").Str("").Key("id").Str("").Key("firmware").Str("").Key("part").Str("").EndObject();
  w.Key("streamer").Str(streamer).Key("lighthouse").Str("").Key("settings");
  JVal settings;
  JParse(SettingsJson(Settings()), settings);
  w.Value(settings);
  WriteEngineConfig(w, cfg);
  w.EndObject();
  return w.str();
}

// Format 2: the first M record before the first input line (C records skipped); false without one.
bool ScanMeta(FILE *f, JVal &meta) {
  long start = std::ftell(f);
  std::string line;
  bool found = false;
  while (!found && ReadLine(f, line)) {
    double pc;
    char kind;
    const char *rest;
    if (!Split(line, pc, kind, rest)) continue;
    if (kind == 'C') {
      long len = std::strtol(rest, nullptr, 10);
      if (len < 0 || std::fseek(f, len, SEEK_CUR) != 0) break;
      std::string tail;
      ReadLine(f, tail);
    } else if (kind == 'M') {
      found = JParse(rest, meta);
    } else if (std::strchr("PFQSBT", kind)) {
      break;
    }
  }
  std::fseek(f, start, SEEK_SET);
  return found;
}

}  // namespace

int main(int argc, char **argv) {
  if (argc == 2 && strcmp(argv[1], "--list-headsets") == 0) return ListHeadsets();
  std::string log, calib, dir, outp, xfp, digestp, eventsp, recordp, metricsp;
  bool gravity = false, learn_timing = false;
  double start = 0, stop = INFINITY;
  for (int i = 1; i < argc; i++) {
    std::string a = argv[i];
    if (a == "--legacy-calib" && i + 1 < argc) calib = argv[++i];
    else if (a == "--dir" && i + 1 < argc) dir = argv[++i];
    else if (a == "--out" && i + 1 < argc) outp = argv[++i];
    else if (a == "--xf" && i + 1 < argc) xfp = argv[++i];
    else if (a == "--digest" && i + 1 < argc) digestp = argv[++i];
    else if (a == "--events" && i + 1 < argc) eventsp = argv[++i];
    else if (a == "--record" && i + 1 < argc) recordp = argv[++i];
    else if (a == "--metrics" && i + 1 < argc) metricsp = argv[++i];
    else if (a == "--gravity") gravity = true;
    else if (a == "--learn-timing") learn_timing = true;
    else if (a == "--start" && i + 1 < argc) start = atof(argv[++i]);
    else if (a == "--stop" && i + 1 < argc) stop = atof(argv[++i]);
    else if (a.size() > 2 && a.compare(0, 2, "--") == 0) return Usage();
    else if (log.empty()) log = a;
    else return Usage();
  }
  if (log.empty()) return Usage();
  if (gravity) return Gravity(log, outp, metricsp);

  FILE *f = fopen(log.c_str(), "rb");
  if (!f) {
    fprintf(stderr, "cannot open %s\n", log.c_str());
    return 1;
  }
  static char buf[1 << 20];
  std::setvbuf(f, buf, _IOFBF, sizeof buf);
  std::string first;
  bool format2 = ReadLine(f, first) && first == kFormat2;
  if (!format2) {
    std::rewind(f);
    if (calib.empty()) {
      fprintf(stderr, "a format 1 recording needs --legacy-calib\n");
      return 2;
    }
  }

  PrintSink sink;
  if (!eventsp.empty() && !(sink.file = fopen(eventsp.c_str(), "w"))) {
    fprintf(stderr, "cannot open %s\n", eventsp.c_str());
    return 1;
  }
  Engine::Config cfg;
  cfg.data_dir = dir;
  cfg.per_headset_state = false;
  cfg.arrival_clock = false;
  cfg.learn_timing = false;
  cfg.learn_grid = false;
  JVal meta;
  if (format2 && ScanMeta(f, meta) && ReadEngineConfig(meta, cfg))
    fprintf(stderr, "M record engine: learn_timing %d arrival_clock %d learn_grid %d per_headset_state %d\n",
            cfg.learn_timing, cfg.arrival_clock, cfg.learn_grid, cfg.per_headset_state);
  if (learn_timing) cfg.learn_timing = true;
  Engine engine(cfg, sink);
  std::unique_ptr<ReplayMetrics> metrics;
  if (!metricsp.empty() && EngineProbe::Last()) metrics.reset(new ReplayMetrics(EngineProbe::Last()));
  sink.metrics = metrics.get();
  if (!format2) {
    std::ifstream cf(calib, std::ios::binary);
    if (!cf) {
      fprintf(stderr, "cannot open %s\n", calib.c_str());
      return 1;
    }
    std::stringstream ss;
    ss << cf.rdbuf();
    engine.SetStreamer("replay");
    std::string err;
    if (!engine.SetRig(ss.str(), &err)) {
      fprintf(stderr, "calibration: %s\n", err.c_str());
      return 1;
    }
  }
  Recorder recorder;
  sink.recorder = &recorder;
  auto on_first = [&](double pc) {
    if (recordp.empty()) return;
    recorder.SetMeta(pc, MetaJson("replay", cfg));
    std::string err;
    if (!recorder.Open(recordp, &err)) {
      fprintf(stderr, "record: %s\n", err.c_str());
      return;
    }
    engine.SetRecorder(&recorder);
  };

  Replay r{engine, sink};
  r.metrics = metrics.get();
  r.out = outp.empty() ? nullptr : fopen(outp.c_str(), "w");
  r.xf = xfp.empty() ? nullptr : fopen(xfp.c_str(), "w");
  FILE *digest = digestp.empty() ? nullptr : fopen(digestp.c_str(), "w");
  engine.SetDigest(digest);
  long nl = 0;
  auto wall = std::chrono::steady_clock::now();
  bool ok = true;
  if (format2) ok = RunFormat2(f, r, on_first, nl);
  else RunFormat1(f, r, on_first, nl, start, stop);
  fclose(f);
  if (!ok) fprintf(stderr, "%s: truncated C record\n", log.c_str());
  EngineStatus st = engine.GetStatus(r.tnow);
  double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - wall).count();
  sink.OnEvent({r.tnow, "replay.done", {FInt("lines", nl), FNum("recording_s", r.tnow - r.t0, 0),
                                        FNum("pose_delay_ms", st.pose_delay_ms, 1), FBool("delay_learned", st.delay_learned)}});
  sink.Line(Fmt("%.3f ", r.tnow) + engine.SpotSummary());
  engine.SetRecorder(nullptr);
  recorder.Close();
  if (metrics && !metrics->Write(metricsp, r.t0, r.tnow)) fprintf(stderr, "cannot write %s\n", metricsp.c_str());
  fprintf(stderr, "replay took %.1f s\n", secs);
  if (sink.file) fclose(sink.file);
  if (r.out) fclose(r.out);
  if (r.xf) fclose(r.xf);
  if (digest) fclose(digest);
  return ok ? 0 : 1;
}
