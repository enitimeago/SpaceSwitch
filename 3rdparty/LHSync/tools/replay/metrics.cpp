#include "tools/replay/metrics.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "core/util/json.h"

namespace lhsync {

namespace {

constexpr double kReplaced = 0.10;   // m at the target point: a replaced alignment this far off counts as wrong
constexpr double kAhead = 2.0;       // m: the target point lies this far ahead of the head, at head height
constexpr double kHindHalf = 150.0;  // s of rays on each side of a hindsight fit
constexpr double kHindEvery = 10.0;  // s between hindsight fits
constexpr double kClockSkip = 60.0;  // s after the first clock sample before clock steps count
constexpr size_t kJitterTicks = 20;  // ticks of a jitter window (1 s at 20 Hz)
constexpr double kFastLo = 30.0, kFastHi = 60.0;  // deg/s: head turn rates of the fast residual

V3 ApplyX(const X4 &x, V3 p) { return Ry(x[0]) * p + V3{x[1], x[2], x[3]}; }
V3 InvX(const X4 &x, V3 q) { return Ry(-x[0]) * (q - V3{x[1], x[2], x[3]}); }
// Distance (m) between where b and a put the point that a puts at q.
double DiffAt(const X4 &a, const X4 &b, V3 q) { return norm(ApplyX(b, InvX(a, q)) - q); }

// Nearest-rank percentile; NaN when empty.
double Pct(std::vector<double> v, double p) {
  if (v.empty()) return NAN;
  size_t k = (size_t)std::min<double>((double)(v.size() - 1), std::floor(p * (double)(v.size() - 1) + 0.5));
  std::nth_element(v.begin(), v.begin() + (long)k, v.end());
  return v[k];
}

const std::string *FieldOf(const Event &e, const char *key) {
  for (const Field &f : e.fields)
    if (f.key && std::strcmp(f.key, key) == 0) return &f.value;
  return nullptr;
}

void NumOrNull(JsonWriter &w, const char *key, double v, double scale = 1e3) {
  w.Key(key);
  if (std::isfinite(v)) w.Num(std::round(v * scale) / scale);
  else w.Null();
}

bool WriteFile(const std::string &path, const std::string &text) {
  FILE *f = std::fopen(path.c_str(), "wb");
  if (!f) return false;
  std::fwrite(text.data(), 1, text.size(), f);
  std::fputc('\n', f);
  std::fclose(f);
  return true;
}

}  // namespace

ReplayMetrics::ReplayMetrics(EngineCore *core) : core_(core) {
  rays_.reserve(1 << 18);
  EngineProbe::OnSighting(*core_, [this](const ProbeSighting &s) {
    rays_.push_back({s.t, s.o, s.d, s.bright, s.head_deg_s});
  });
}

void ReplayMetrics::OnStations(double t, size_t count) {
  if (t_two_ < 0 && count >= 2) t_two_ = t;
}

void ReplayMetrics::OnClockSample(double hs) {
  ClockSync now = EngineProbe::Clock(*core_);
  double pc_now, pc_prev;
  if (!now.Map(hs, pc_now)) return;
  if (t_clock0_ < 0) t_clock0_ = pc_now;
  // The mapping's change since the previous sample, at this sample's headset time.
  if (clock_has_ && pc_now - t_clock0_ >= kClockSkip && clock_prev_.Map(hs, pc_prev))
    clock_max_ms_ = std::max(clock_max_ms_, std::fabs(pc_now - pc_prev) * 1e3);
  clock_prev_ = now;
  clock_has_ = true;
}

void ReplayMetrics::OnEvent(const Event &e) {
  if (!e.code) return;
  if (std::strcmp(e.code, "timing.estimate") == 0 && learned_t_ < 0) {
    learned_t_ = e.t;
    if (const std::string *v = FieldOf(e, "pose_delay_ms")) learned_ms_ = std::atof(v->c_str());
  } else if (std::strcmp(e.code, "level.step") == 0) {
    if (level_t_ < 0) level_t_ = e.t;
    level_steps_++;
    if (const std::string *v = FieldOf(e, "step_deg")) level_step_max_ = std::max(level_step_max_, std::fabs(std::atof(v->c_str())));
  }
}

void ReplayMetrics::OnTick(double t, bool step) {
  Tick tk{};
  tk.t = t;
  tk.locked = EngineProbe::Locked(*core_);
  tk.applied = EngineProbe::Applied(*core_, tk.x);
  double th;
  const PoseHistory &ph = EngineProbe::poses(*core_);
  V3 head;
  if (ph.Latest(head, &th)) {
    M3 R;
    V3 p;
    if (ph.At(th, R, p)) {
      V3 fw = R * V3{0, 0, -1};
      double n = std::hypot(fw.x, fw.z);
      tk.at = n > 1e-6 ? head + V3{fw.x / n * kAhead, 0, fw.z / n * kAhead} : head + V3{0, 0, -kAhead};
      tk.head = true;
    }
  }
  ticks_.push_back(tk);
  if (!step) return;
  const Solver &s = EngineProbe::solver(*core_);
  Step st;
  st.t = t;
  st.has_x = s.has_x();
  st.x = s.x();
  st.locked = tk.locked;
  st.resets = s.resets();
  st.brk = EngineProbe::PoseBreaks(*core_);
  std::vector<std::string> keys;
  s.Stations(keys, st.S, st.Z);
  steps_.push_back(std::move(st));
}

const ReplayMetrics::Tick *ReplayMetrics::TickAt(double t) const {
  auto it = std::lower_bound(ticks_.begin(), ticks_.end(), t, [](const Tick &a, double v) { return a.t < v; });
  if (it == ticks_.end()) return ticks_.empty() ? nullptr : &ticks_.back();
  return &*it;
}

V3 ReplayMetrics::Target(const Tick *tk) const {
  if (tk && tk->head) return tk->at;
  return V3{0, 1.6, -kAhead};
}

bool ReplayMetrics::Write(const std::string &path, double t0, double t1) {
  // The time two stations were listed; a snapshot from before the first input counts from the start.
  const double two = t_two_ >= 0 ? std::max(t_two_, t0) : -1;
  // Lock.
  double t_lock = NAN, locked_s = 0, listed_s = 0;
  for (auto &s : steps_)
    if (s.locked && two >= 0 && s.t >= two) { t_lock = s.t; break; }
  for (size_t i = 1; i < ticks_.size(); i++) {
    double dt = ticks_[i].t - ticks_[i - 1].t;
    if (two < 0 || ticks_[i].t < two) continue;
    listed_s += dt;
    if (ticks_[i].locked) locked_s += dt;
  }
  // Acquisitions, and replaced alignments over kReplaced away (not across a pose break).
  int acq = 0, wrong = 0;
  double wrong_s = 0, last_reset_t = NAN;
  int last_brk = 0;
  X4 prev{};
  bool have_prev = false;
  for (size_t i = 0; i < steps_.size(); i++) {
    const Step &s = steps_[i];
    bool reset = i == 0 ? s.resets > 0 : s.resets != steps_[i - 1].resets;
    if (reset && s.has_x) {
      acq++;
      if (have_prev && s.brk == last_brk && DiffAt(prev, s.x, Target(TickAt(s.t))) > kReplaced) {
        wrong++;
        wrong_s += s.t - last_reset_t;
      }
      last_reset_t = s.t;
      last_brk = s.brk;
    }
    if (s.has_x) {
      prev = s.x;
      have_prev = true;
    }
  }
  // Sighting residuals after lock: bright sightings within GATE of a station under the fit of the next step.
  std::vector<double> res, res_fast;
  {
    size_t si = 0;
    for (const Ray &a : rays_) {
      if (!a.bright) continue;
      while (si < steps_.size() && steps_[si].t < a.t) si++;
      if (si >= steps_.size()) break;
      const Step &s = steps_[si];
      if (!s.has_x || !s.locked || s.S.size() < 2) continue;
      std::vector<V3> P, Zq;
      Solver::Predict(s.x, s.S, s.Z, P, Zq);
      int k;
      double ang;
      Solver::Nearest(P, Zq, a.o, a.d, k, ang);
      if (!(ang < GATE)) continue;
      res.push_back(ang);
      if (a.w >= kFastLo && a.w < kFastHi) res_fast.push_back(ang);
    }
  }
  // Jitter of the applied transform: 1 s windows while locked, rms spread of the target point (mm).
  std::vector<double> jit;
  for (size_t i = 0; i + kJitterTicks < ticks_.size(); i += kJitterTicks) {
    bool ok = true;
    for (size_t j = i; j <= i + kJitterTicks && ok; j++) ok = ticks_[j].locked && ticks_[j].applied;
    if (!ok) continue;
    V3 L = InvX(ticks_[i].x, Target(&ticks_[i]));
    V3 m{};
    std::vector<V3> pts;
    for (size_t j = i; j <= i + kJitterTicks; j++) {
      pts.push_back(ApplyX(ticks_[j].x, L));
      m += pts.back();
    }
    m = m * (1.0 / (double)pts.size());
    double s2 = 0;
    for (auto &p : pts) s2 += dot(p - m, p - m);
    jit.push_back(std::sqrt(s2 / (double)pts.size()) * 1000);
  }
  // Hindsight: every kHindEvery s while locked, a fit of the bright rays within kHindHalf s on both sides (same pose
  // segment); the applied transform against it at the target point (cm).
  std::vector<double> hind;
  {
    std::vector<const Ray *> br;
    for (auto &a : rays_)
      if (a.bright) br.push_back(&a);
    double last = -1e18;
    for (size_t i = 0; i < steps_.size(); i++) {
      const Step &s = steps_[i];
      if (!s.locked || !s.has_x || s.t - last < kHindEvery || s.S.size() < 2) continue;
      last = s.t;
      double a0 = s.t - kHindHalf, a1 = s.t + kHindHalf;
      for (size_t j = i; j-- > 0;)
        if (steps_[j].brk != s.brk) { a0 = std::max(a0, steps_[j].t); break; }
      for (size_t j = i; j < steps_.size(); j++)
        if (steps_[j].brk != s.brk) { a1 = std::min(a1, steps_[j].t - 1); break; }
      std::vector<V3> O, D;
      auto lo = std::lower_bound(br.begin(), br.end(), a0, [](const Ray *r, double t) { return r->t < t; });
      for (auto it = lo; it != br.end() && (*it)->t <= a1; ++it) {
        O.push_back((*it)->o);
        D.push_back((*it)->d);
      }
      X4 h;
      bool cond = false;
      if (!EngineProbe::FitRays(*core_, O, D, s.x, s.S, s.Z, h, cond) || !cond) continue;
      const Tick *tk = TickAt(s.t);
      if (tk && tk->applied) hind.push_back(DiffAt(h, tk->x, Target(tk)) * 100);
    }
  }

  JsonWriter w(1);
  w.BeginObject();
  NumOrNull(w, "recording_s", t1 - t0, 1e1);
  NumOrNull(w, "stations_listed_s", two >= 0 ? two - t0 : NAN, 1e2);
  NumOrNull(w, "lock_s", two >= 0 ? t_lock - two : NAN, 1e2);
  NumOrNull(w, "locked_share", listed_s > 0 ? locked_s / listed_s : NAN, 1e4);
  w.Key("acquisitions").Int(acq);
  w.Key("replaced_10cm").Int(wrong);
  NumOrNull(w, "replaced_10cm_s", wrong_s, 1e1);
  w.Key("residual_n").Int((int64_t)res.size());
  NumOrNull(w, "residual_med_deg", Pct(res, 0.5), 1e4);
  NumOrNull(w, "residual_p90_deg", Pct(res, 0.9), 1e4);
  NumOrNull(w, "residual_fast_med_deg", Pct(res_fast, 0.5), 1e4);
  w.Key("hindsight_n").Int((int64_t)hind.size());
  NumOrNull(w, "hindsight_med_cm", Pct(hind, 0.5), 1e3);
  NumOrNull(w, "hindsight_p90_cm", Pct(hind, 0.9), 1e3);
  NumOrNull(w, "jitter_p95_mm", Pct(jit, 0.95), 1e3);
  NumOrNull(w, "clock_step_max_ms", clock_max_ms_ >= 0 ? clock_max_ms_ : NAN, 1e3);
  NumOrNull(w, "pose_delay_ms", EngineProbe::PoseDelay(*core_) * 1e3, 1e2);
  NumOrNull(w, "pose_delay_learned_ms", learned_t_ >= 0 ? learned_ms_ : NAN, 1e2);
  NumOrNull(w, "pose_delay_learned_s", learned_t_ >= 0 ? learned_t_ - t0 : NAN, 1e1);
  NumOrNull(w, "level_s", level_t_ >= 0 && two >= 0 ? level_t_ - two : NAN, 1e1);
  NumOrNull(w, "level_step_max_deg", level_steps_ ? level_step_max_ : NAN, 1e3);
  w.Key("level_source").Str(level_steps_ ? "cameras" : "none");
  w.EndObject();
  return WriteFile(path, w.str());
}

void GravityMetrics::OnWindow(double t) {
  if (t_first_w_ < 0) t_first_w_ = t;
}

void GravityMetrics::OnFit(double t, double tx, double tz, int state) {
  fits_++;
  if (state != 0) return;
  applied_++;
  if (t_apply_ < 0) t_apply_ = t;
  if (have_) step_max_ = std::max(step_max_, std::hypot(tx - last_tx_, tz - last_tz_));
  last_tx_ = tx;
  last_tz_ = tz;
  have_ = true;
}

bool GravityMetrics::Write(const std::string &path) const {
  JsonWriter w(1);
  w.BeginObject();
  w.Key("gravity_fits").Int(fits_);
  w.Key("gravity_applied").Int(applied_);
  NumOrNull(w, "level_s", t_apply_ >= 0 && t_first_w_ >= 0 ? t_apply_ - t_first_w_ : NAN, 1e1);
  NumOrNull(w, "level_step_max_deg", have_ ? step_max_ : NAN, 1e3);
  NumOrNull(w, "level_tilt_end_deg", have_ ? std::hypot(last_tx_, last_tz_) : NAN, 1e3);
  w.Key("level_source").Str(have_ ? "imu" : "none");
  w.EndObject();
  return WriteFile(path, w.str());
}

}  // namespace lhsync
