// Replay metrics without ground truth (lhsync_replay --metrics): lock, acquisitions, sighting residuals, the applied
// transform against a fit of the rays on both sides, jitter, clock mapping steps, pose delay, level.
#pragma once
#include <string>
#include <vector>

#include "core/engine/probe.h"
#include "core/util/event.h"

namespace lhsync {

class ReplayMetrics {
 public:
  explicit ReplayMetrics(EngineCore *core);
  void OnStations(double t, size_t count);
  void OnClockSample(double headset_s);
  void OnEvent(const Event &e);
  // After each Tick at t; step: the Tick ran a solver step.
  void OnTick(double t, bool step);
  // Computes the metrics and writes them as one JSON object. t0, t1: first and last input time of the recording.
  bool Write(const std::string &path, double t0, double t1);

 private:
  struct Ray { double t; V3 o, d; bool bright; double w; };
  struct Tick { double t; bool locked, applied; X4 x; bool head; V3 at; };
  struct Step {
    double t;
    bool has_x, locked;
    X4 x;
    int resets, brk;
    std::vector<V3> S, Z;
  };
  EngineCore *core_;
  std::vector<Ray> rays_;
  std::vector<Tick> ticks_;
  std::vector<Step> steps_;
  double t_two_ = -1;      // first time two or more stations were listed
  double t_clock0_ = -1;   // first clock sample
  double clock_max_ms_ = -1;
  bool clock_has_ = false;
  ClockSync clock_prev_;
  double learned_t_ = -1, learned_ms_ = 0;
  double level_t_ = -1, level_step_max_ = 0;
  int level_steps_ = 0;
  V3 Target(const Tick *tk) const;
  const Tick *TickAt(double t) const;
};

// Level metrics of a gravity replay from its "I gravity" lines: time from the first W line to the first applied fit,
// the largest step between applied fits (deg), the source at the end.
class GravityMetrics {
 public:
  void OnWindow(double t);
  void OnFit(double t, double tx_deg, double tz_deg, int state);
  bool Write(const std::string &path) const;

 private:
  double t_first_w_ = -1, t_apply_ = -1, step_max_ = 0, last_tx_ = 0, last_tz_ = 0;
  bool have_ = false;
  long fits_ = 0, applied_ = 0;
};

}  // namespace lhsync
