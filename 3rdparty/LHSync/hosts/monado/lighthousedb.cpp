#include "hosts/monado/lighthousedb.h"

#include <stdlib.h>
#include <sys/stat.h>

#include <cmath>
#include <map>

#include "core/math/mat.h"
#include "core/math/quat.h"
#include "core/util/files.h"
#include "core/util/json.h"
#include "core/util/strings.h"
#include "platform/paths.h"

namespace lhsync {
namespace monado {

namespace {

M3 Rx(double a) {
  M3 r;
  double c = std::cos(a), s = std::sin(a);
  r.m[1][1] = c; r.m[1][2] = -s;
  r.m[2][1] = s; r.m[2][2] = c;
  return r;
}

M3 Rz(double a) {
  M3 r;
  double c = std::cos(a), s = std::sin(a);
  r.m[0][0] = c; r.m[0][1] = -s;
  r.m[1][0] = s; r.m[1][1] = c;
  return r;
}

// A number, or a string that holds one.
bool Number(const JVal *v, double *out) {
  if (!v) return false;
  if (v->t == JVal::Num) {
    *out = v->n;
    return true;
  }
  if (v->t == JVal::Str && !v->s.empty()) {
    char *end = nullptr;
    double d = std::strtod(v->s.c_str(), &end);
    if (end && *end == 0) {
      *out = d;
      return true;
    }
  }
  return false;
}

std::string SerialOf(double n) { return Fmt("LHB-%08X", (unsigned)(uint32_t)(int64_t)n); }

}  // namespace

bool ParseLighthouseDb(const std::string &text, std::vector<StationPose> *out, std::string *error, bool *level) {
  if (level) *level = false;
  JVal db;
  if (!JParse(text, db)) {
    if (error) *error = "not JSON";
    return false;
  }
  const JVal *us = db.get("known_universes");
  const JVal *best = nullptr;
  size_t best_n = 0;
  double best_id = 0;
  if (us && us->t == JVal::Arr) {
    for (const JVal &u : us->a) {
      const JVal *bs = u.get("base_stations");
      if (!bs || bs->t != JVal::Arr || bs->a.empty()) continue;
      double id = 0;
      Number(u.get("id"), &id);
      if (!best || bs->a.size() > best_n || (bs->a.size() == best_n && id > best_id)) {
        best = &u;
        best_n = bs->a.size();
        best_id = id;
      }
    }
  }
  if (!best) {
    out->clear();
    return true;
  }
  double pitch = 0, roll = 0;
  if (const JVal *t = best->get("tilt")) {
    const bool both = Number(t->get("pitch"), &pitch) & Number(t->get("roll"), &roll);
    if (level) *level = both;
  }
  M3 tilt = Rx(-pitch) * Rz(-roll);

  std::map<std::string, int> channel;
  if (const JVal *bs = db.get("base_stations")) {
    if (bs->t == JVal::Arr) {
      for (const JVal &b : bs->a) {
        const JVal *cfg = b.get("config");
        const JVal *dyn = b.get("dynamic_states");
        double sn = 0;
        if (!cfg || !Number(cfg->get("serialNumber"), &sn) || !dyn || dyn->t != JVal::Arr) continue;
        for (const JVal &d : dyn->a) {
          const JVal *st = d.get("dynamic_state");
          double ch = 0;
          if (st && Number(st->get("sobChannel"), &ch) && ch >= 1 && ch <= 16) channel[SerialOf(sn)] = (int)ch;
        }
      }
    }
  }

  std::vector<StationPose> list;
  for (const JVal &b : best->get("base_stations")->a) {
    double sn = 0;
    const JVal *tp = b.get("target_pose");
    if (!Number(b.get("base_serial_number"), &sn) || !tp) continue;
    double target = 0;
    if (Number(tp->get("target_serial_number"), &target) && target != 0) continue;
    const JVal *pp = tp->get("pose");
    if (!pp || pp->t != JVal::Arr || pp->a.size() != 7) continue;
    std::vector<double> p = pp->nums();
    bool finite = true;
    for (double v : p) finite = finite && std::isfinite(v);
    double qn = std::sqrt(p[0] * p[0] + p[1] * p[1] + p[2] * p[2] + p[3] * p[3]);
    if (!finite || !(qn > 0.5)) continue;
    M3 Ru = ToM3(Quat{p[3], p[0], p[1], p[2]});
    V3 t{p[4], p[5], p[6]};
    M3 Rs = T(Ru);
    V3 ps = (Rs * t) * -1.0;
    StationPose s;
    s.serial = SerialOf(sn);
    s.p = tilt * ps;
    s.R = tilt * Rs;
    auto c = channel.find(s.serial);
    if (c != channel.end()) {
      s.channel = c->second;
      s.generation = Generation::V2;
    }
    list.push_back(s);
  }
  *out = std::move(list);
  return true;
}

std::string DefaultLighthouseDbPath() {
  std::string cfg = platform::SteamVrConfigDir();
  if (!cfg.empty()) return cfg + "/lighthouse/lighthousedb.json";
  const char *h = getenv("HOME");
  if (h && *h) return std::string(h) + "/.local/share/Steam/config/lighthouse/lighthousedb.json";
  return "";
}

bool LighthouseDbFile::Read(double now, std::vector<StationPose> *stations) {
  if (now >= next_check_) {
    next_check_ = now + kCheckEveryS;
    struct stat sb;
    if (path_.empty() || stat(path_.c_str(), &sb) != 0) {
      seen_ = false;
      stations_.clear();
    } else {
      int64_t mt = (int64_t)sb.st_mtim.tv_sec * 1000000000 + sb.st_mtim.tv_nsec;
      if (!seen_ || mt != mtime_ns_ || (int64_t)sb.st_size != size_) {
        seen_ = true;
        mtime_ns_ = mt;
        size_ = (int64_t)sb.st_size;
        std::string text;
        std::vector<StationPose> list;
        if (ReadFile(path_, text) && ParseLighthouseDb(text, &list, nullptr, &level_)) {
          stations_ = std::move(list);
          parses_++;
        } else {
          failures_++;
        }
      }
    }
  }
  if (stations_.empty()) return false;
  *stations = stations_;
  return true;
}

}  // namespace monado
}  // namespace lhsync
