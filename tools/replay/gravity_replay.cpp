#include "tools/replay/gravity_replay.h"

#include <cmath>
#include <cstdlib>
#include <cstring>

#include "core/gravity/gravity_filter.h"
#include "core/util/strings.h"

namespace lhsync {

namespace {

// "<ns> <kind>": the time and the offset of the kind. false when the line has no leading integer time.
bool LineHead(const std::string &line, long long &ns, size_t &kind) {
  const char *b = line.c_str();
  char *e = nullptr;
  ns = std::strtoll(b, &e, 10);
  if (e == b || *e != ' ') return false;
  kind = (size_t)(e - b) + 1;
  return kind < line.size();
}

// The fields after "W ": device, T, spin, y (3), M (9, row-major).
bool ParseWindow(const char *p, double t, GravityWindow &w) {
  while (*p == ' ') p++;
  const char *dev = p;
  while (*p && *p != ' ') p++;
  if (p == dev) return false;
  w.dev.assign(dev, (size_t)(p - dev));
  double v[14];
  for (double &x : v) {
    char *e = nullptr;
    x = std::strtod(p, &e);
    if (e == p) return false;
    p = e;
  }
  w.T = v[0];
  w.spin = v[1];
  w.y = {v[2], v[3], v[4]};
  for (int r = 0; r < 3; r++)
    for (int c = 0; c < 3; c++) w.M.m[r][c] = v[5 + r * 3 + c];
  w.t = t;
  return true;
}

}  // namespace

GravityReplayCounts ReplayGravity(const LineReader &read, const LineWriter &write) {
  GravityReplayCounts n;
  GravityFilter filter("", nullptr);
  filter.SetRecord([&](double t, const std::string &line) {
    if (!StartsWith(line, "I gravity ")) return;
    write(Fmt("%lld %s", (long long)std::llround(t * 1e9), line.c_str()));
    n.fits++;
  });
  long long now_ns = 0;
  bool have_clock = false, pending = false, first = true, format2 = false;
  std::string line;
  while (read(line)) {
    if (first) {
      first = false;
      format2 = line == "LHSYNC-RECORDING 2";
      if (format2) continue;
    }
    long long ns;
    size_t k;
    if (!LineHead(line, ns, k)) continue;
    if (line[k] == 'K' && k + 1 < line.size() && line[k + 1] == ' ') {
      filter.SetFrameKey(line.substr(k + 2), ns / 1e9);
      continue;
    }
    if (format2) {
      if (line.compare(k, 10, "I gravity ") == 0) filter.FitIfDue(ns / 1e9);
      if (line[k] != 'W') continue;
    }
    if (line[k] == 'W' && k + 1 < line.size() && line[k + 1] == ' ') {
      n.windows++;
      GravityWindow w;
      if (!ParseWindow(line.c_str() + k + 1, ns / 1e9, w)) {
        n.malformed++;
        continue;
      }
      filter.AddWindow(w);
      pending = !format2;
      continue;
    }
    if (!have_clock || ns > now_ns) now_ns = ns;
    have_clock = true;
    if (pending) {
      filter.FitIfDue(now_ns / 1e9);
      pending = false;
    }
  }
  if (pending && have_clock) filter.FitIfDue(now_ns / 1e9);
  return n;
}

}  // namespace lhsync
