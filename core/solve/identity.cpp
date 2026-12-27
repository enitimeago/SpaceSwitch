// The channel check: sightings scored against the stations' rotor periods.
#include "core/solve/solver.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <unordered_map>

#include "core/math/linalg.h"
#include "core/solve/body.h"
#include "core/solve/constants.h"
#include "core/solve/identity.h"
#include "core/solve/rays.h"

namespace lhsync {

// Turns per second the phase of rotor period tau moves from one short frame to the next.
static double Drift(double tau, double P) {
  double f = std::fmod(P / tau, 1.0);
  return std::min(f, 1 - f) / P;
}

// How the frames that saw a station (of the frames it was in view of, sorted by camera, then time) follow the phase of
// each period, against made-up periods near it, on the same per-camera windows of whole turns of the slowest drift.
bool SeenScores(const std::vector<InView> &s, const std::vector<double> &tau, double P, std::vector<double> &sc) {
  const double kTurns = 2, kEps[] = {0.0015, 0.0025, 0.0035, 0.0045, 0.0055, 0.0065, 0.0075, 0.0085};
  const int kMinN = 60, kMinSeen = 20;
  sc.assign(tau.size(), 0.0);
  double rate = kInf;
  for (double t : tau) rate = std::min(rate, Drift(t, P));
  if (tau.empty() || !(rate > 0)) return false;
  double W = std::max(20.0, (kTurns + 1) / rate);
  struct Win { size_t a, b; double p; };  // frames [a, b), share seen
  std::vector<Win> win;
  int n = 0, ns = 0;
  for (size_t i = 0; i < s.size();) {
    size_t j = i;
    while (j < s.size() && s[j].cam == s[i].cam && s[j].g < s[i].g + W) j++;
    double turns = std::floor((s[j - 1].g - s[i].g) * rate);
    if (turns >= kTurns) {
      size_t k = i;
      int seen = 0;
      for (; k < j && s[k].g < s[i].g + turns / rate; k++) seen += s[k].seen;
      if (seen > 0 && seen < (int)(k - i)) {
        win.push_back({i, k, seen / (double)(k - i)});
        n += (int)(k - i);
        ns += seen;
      }
    }
    i = j;
  }
  if (n < kMinN || ns < kMinSeen) return false;
  auto R = [&](double T) {
    double tot = 0;
    for (auto &w : win) {
      double c = 0, sn = 0, g0 = s[w.a].g;
      for (size_t k = w.a; k < w.b; k++) {
        double a = 2 * kPi * (s[k].g - g0) / T, e = s[k].seen - w.p;
        c += e * std::cos(a);
        sn += e * std::sin(a);
      }
      tot += std::hypot(c, sn);
    }
    return tot / n;
  };
  auto score = [&](double tau) {
    double null = 0;
    for (double e : kEps) null += R(tau * (1 + e)) + R(tau * (1 - e));
    return std::max(0.0, R(tau) - null / (2 * (sizeof kEps / sizeof kEps[0])));
  };
  for (size_t i = 0; i < tau.size(); i++) sc[i] = score(tau[i]);
  return true;
}

// The columns given to the rows, one each, for the largest sum of w[row][column] (rows <= columns): Hungarian method.
static std::vector<int> Assign(const std::vector<std::vector<double>> &w) {
  int n = (int)w.size(), m = n ? (int)w[0].size() : 0;
  std::vector<double> u(n + 1, 0.0), v(m + 1, 0.0);
  std::vector<int> p(m + 1, 0), way(m + 1, 0);
  for (int i = 1; i <= n; i++) {
    p[0] = i;
    int j0 = 0;
    std::vector<double> minv(m + 1, kInf);
    std::vector<char> used(m + 1, 0);
    do {
      used[j0] = 1;
      int i0 = p[j0], j1 = 0;
      double delta = kInf;
      for (int j = 1; j <= m; j++) {
        if (used[j]) continue;
        double cur = -w[i0 - 1][j - 1] - u[i0] - v[j];
        if (cur < minv[j]) { minv[j] = cur; way[j] = j0; }
        if (minv[j] < delta) { delta = minv[j]; j1 = j; }
      }
      for (int j = 0; j <= m; j++) {
        if (used[j]) { u[p[j]] += delta; v[j] -= delta; }
        else minv[j] -= delta;
      }
      j0 = j1;
    } while (p[j0]);
    do {
      int j1 = way[j0];
      p[j0] = p[j1];
      j0 = j1;
    } while (j0);
  }
  std::vector<int> c(n, -1);
  for (int j = 1; j <= m; j++)
    if (p[j]) c[p[j] - 1] = j - 1;
  return c;
}

bool Solver::RotorContext(const std::vector<std::string> &keys, RotorCtx &c) {
  c.P = frame_p_;
  if (!(c.P > 0) || keys.size() < 2) return false;
  std::vector<double> tau(keys.size(), 0.0);
  {
    std::lock_guard<std::mutex> g(m_);
    for (size_t k = 0; k < keys.size(); k++) {
      auto it = ch_.find(keys[k]);
      if (it != ch_.end()) tau[k] = RotorPeriod(it->second);
    }
  }
  if (!in_image_) return false;
  c.u.clear();
  c.tu.clear();
  for (size_t k = 0; k < keys.size(); k++)
    if (tau[k] && std::count(tau.begin(), tau.end(), tau[k]) == 1) { c.u.push_back(k); c.tu.push_back(tau[k]); }
  if (c.u.size() < 2) return false;
  c.r = Bright(GetRays(since_));
  c.fr.clear();
  {
    std::lock_guard<std::mutex> g(m_);
    for (auto &f : frames_)
      if (f.t >= since_) c.fr.push_back(f);
  }
  return true;
}

bool Solver::RotorNaming(const RotorCtx &c, const X4 &x, size_t nkeys, const std::vector<V3> &S,
                         const std::vector<V3> &Z, RotorId &o) const {
  const Rays &r = c.r;
  const std::vector<size_t> &u = c.u;
  std::vector<V3> &Zq = o.Zq;
  Predict(x, S, Z, o.Pq, Zq);
  std::vector<std::set<std::pair<int, double>>> saw(nkeys);  // (camera, frame) with a sighting within 1 deg
  for (size_t n = 0; n < r.size(); n++) {
    if (!std::isfinite(r.G[n])) continue;
    int k;
    double a;
    Nearest(o.Pq, Zq, r.O[n], r.D[n], k, a);
    if (a < 1.0) saw[k].insert({r.C[n], r.G[n]});
  }
  std::vector<std::vector<InView>> in(nkeys);
  for (auto &f : c.fr)
    for (size_t k = 0; k < nkeys; k++) {
      V3 U = o.Pq[k] - f.o;
      double d = norm(U);
      if (!(dot(U, Zq[k]) >= 0.2 * d) || !in_image_(f.cam, T(f.R) * (U * (1 / d)))) continue;
      in[k].push_back({f.cam, f.g, saw[k].count({f.cam, f.g}) > 0});
    }
  for (auto &v : in)
    std::sort(v.begin(), v.end(), [](const InView &a, const InView &b) { return a.cam != b.cam ? a.cam < b.cam : a.g < b.g; });
  o.at.clear();
  o.sc.clear();
  for (size_t i = 0; i < u.size(); i++) {
    std::vector<double> sc;
    if (!SeenScores(in[u[i]], c.tu, c.P, sc)) continue;
    o.at.push_back(i);
    o.sc.push_back(sc);
  }
  if (o.at.empty()) return false;
  std::vector<std::vector<double>> w = o.sc;
  for (size_t n = 0; n < w.size(); n++) w[n][o.at[n]] += 1e-9;  // a tie goes to the station's own place
  o.is = Assign(w);
  o.gain = 0;
  for (size_t n = 0; n < o.at.size(); n++) o.gain += o.sc[n][o.is[n]] - o.sc[n][o.at[n]];
  return true;
}

// The sightings at each station's place are scored against every station's rotor period; each station gets the place
// whose sightings follow its rotor best.
void Solver::CheckIdentity(double now, const std::vector<std::string> &keys, const std::vector<V3> &S,
                           const std::vector<V3> &Z) {
  RotorCtx ctx;
  if (!RotorContext(keys, ctx)) return;
  const std::vector<size_t> &u = ctx.u;
  const Rays &r = ctx.r;
  using Id = RotorId;
  auto identify = [&](const X4 &x, Id &o) { return RotorNaming(ctx, x, keys.size(), S, Z, o); };
  Id cur;
  if (!identify(x_, cur)) return;
  auto say = [&](const std::string &key, const char *code, std::vector<Field> f) {  // once per alignment
    if (key == id_said_) return;
    id_said_ = key;
    emit_(code, std::move(f));
  };
  size_t N = cur.at.size();
  std::vector<size_t> moved;
  for (size_t n = 0; n < N; n++)
    if (cur.is[n] != (int)cur.at[n]) moved.push_back(n);
  if (!moved.empty() && cur.gain > kSwapGain) {
    // The places whose sightings name a rotor by kNamed over the others. Fewer than two such: every scored place as named.
    std::vector<char> clear(N, 0);
    for (size_t n = 0; n < N; n++) {
      double other = 0;
      for (size_t i = 0; i < u.size(); i++)
        if ((int)i != cur.is[n]) other = std::max(other, cur.sc[n][i]);
      clear[n] = cur.sc[n][cur.is[n]] - other >= kNamed;
    }
    if (std::count(clear.begin(), clear.end(), 1) < 2) clear.assign(N, 1);
    std::vector<std::pair<size_t, size_t>> pr;  // (station, the station whose place it is at), by station
    std::vector<int> named(keys.size(), -1);  // by place: the station there
    for (size_t n = 0; n < N; n++)
      if (clear[n]) {
        pr.push_back({u[cur.is[n]], u[cur.at[n]]});
        named[u[cur.at[n]]] = (int)u[cur.is[n]];
      }
    std::sort(pr.begin(), pr.end());
    std::string who, at;  // the stations involved; "<station>@<place>" pairs
    std::vector<Field> ev;
    if (moved.size() == 2 && cur.is[moved[0]] == (int)cur.at[moved[1]] && cur.is[moved[1]] == (int)cur.at[moved[0]]) {
      who = keys[u[cur.at[moved[0]]]] + "," + keys[u[cur.at[moved[1]]]];
      ev = {FStr("kind", "swapped"), FStr("stations", who)};
    } else {
      who = "all";
      for (size_t n : moved) at += (at.empty() ? "" : ",") + keys[u[cur.is[n]]] + "@" + keys[u[cur.at[n]]];
      ev = {FStr("kind", "mixed"), FStr("station_at_place", at)};
    }
    ev.push_back(FNum("gain", cur.gain, 2));
    auto told = [&](const char *outcome) {
      std::vector<Field> g = ev;
      g.push_back(FStr("outcome", outcome));
      return g;
    };
    if (pr.size() < 2) {
      say("one " + who, "identity.mixed", told("one_station_placed"));
      return;
    }
    std::vector<V3> Ss, Qs;
    for (auto &e : pr) {
      Ss.push_back(S[e.first]);
      Qs.push_back(cur.Pq[e.second]);
    }
    // Start: the places; then the sightings that named the rotors, each on the station it named; then all sightings.
    X4 xs = YawFit(Ss, Qs);
    std::vector<int> whose(r.size(), -1);
    for (size_t n = 0; n < r.size(); n++) {
      int k;
      double a;
      Nearest(cur.Pq, cur.Zq, r.O[n], r.D[n], k, a);
      if (a < 1.0) whose[n] = named[k];
    }
    for (int i = 0; i < 4; i++) {  // four rounds
      FitR f = Fit(xs, S, Z, r, now, 0, nullptr, nullptr, 180, nullptr, &whose);
      if (!f.ok) break;
      xs = f.x;
    }
    for (double gate : {1.5, 0.6}) {
      FitR f = Fit(xs, S, Z, r, now, gate, nullptr);
      if (!f.ok) break;
      xs = f.x;
    }
    int sc = ThinnedScore(x_, now), sw = ThinnedScore(xs, now);
    // The devices worn or held decide before the rotors (the mirror check goes by them).
    double dc, ds, mc = NAN, ms = NAN;
    std::string how;
    Id nw;
    const int body = BodyFavours(x_, xs, dc, ds, how, &mc, &ms);
    // A tilt of raw space lowers the support of the right alignment and can leave that of a turned one. The support is
    // not asked for when the worn devices favour the switch or the rotors name the stations clearly.
    const bool sure = body == 2 || cur.gain >= kSwapClear;
    if (body == 1) {
      std::vector<Field> g = told("body");
      AddBody(g, how, dc, ds, mc, ms);
      say("body " + who, "identity.mixed", g);
    } else if (Apart(xs, x_, S) < 0.3) {
      say("same " + who, "identity.mixed", told("no_fit"));
    } else if (!sure && !(sc > 0 && sw >= kSwapFit * sc)) {
      std::vector<Field> g = told("worse");
      g.push_back(FInt("support", sw));
      g.push_back(FInt("current_support", sc));
      say("kept " + who, "identity.mixed", g);
    } else if (identify(xs, nw) && nw.gain > kSwapGain) {
      say("still " + who, "identity.mixed", told("still_mixed"));
    } else {
      std::vector<Field> g = ev;
      g.insert(g.end(), {FNum("yaw_deg", xs[0] * kDeg, 2), FNum("tx_m", xs[1], 3), FNum("ty_m", xs[2], 3),
                         FNum("tz_m", xs[3], 3), FInt("support", sw), FInt("current_support", sc)});
      emit_("identity.switched", g);
      Reset(xs);
      has_acq_x_ = false;
    }
    return;
  }
  // The next best naming: one station at another's place, or two swapped.
  double alt = -kInf;
  for (size_t n = 0; n < N; n++)
    for (size_t i = 0; i < u.size(); i++) {
      if (i == cur.at[n]) continue;
      double g = cur.sc[n][i] - cur.sc[n][cur.at[n]];
      for (size_t m = 0; m < N; m++)
        if (cur.at[m] == i) g += cur.sc[m][cur.at[n]] - cur.sc[m][i];
      alt = std::max(alt, g);
    }
  if (N >= 2 && alt < -kSwapGain) {
    std::string who;
    for (size_t n = 0; n < N; n++) who += (n == 0 ? "" : ",") + keys[u[cur.at[n]]];
    say("ok " + who, "identity.ok", {FStr("stations", who), FNum("margin", -alt, 2)});
  }
}

}  // namespace lhsync
