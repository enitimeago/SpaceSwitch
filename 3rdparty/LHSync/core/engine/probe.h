// EngineProbe: read access to an engine's state for measuring tools (lhsync_replay --metrics).
#pragma once
#include <functional>
#include <string>
#include <vector>

#include "core/engine/engine_core.h"

namespace lhsync {

struct EngineProbe {
  // The EngineCore constructed last on this thread and not yet destroyed; nullptr when none.
  static EngineCore *Last();
  static void Register(EngineCore *core);
  static void Unregister(EngineCore *core);

  // Called with every sighting the engine hands to its solver; empty: none.
  static void OnSighting(EngineCore &c, std::function<void(const ProbeSighting &)> f) { c.probe_ = std::move(f); }

  // State after the last Tick.
  static bool Locked(const EngineCore &c) { return c.locked_; }
  // The applied alignment (reference frame to headset space); false while none is applied.
  static bool Applied(const EngineCore &c, X4 &x) {
    x = c.applied_;
    return c.have_applied_;
  }
  static int PoseBreaks(const EngineCore &c) { return c.brk_seen_; }
  static double PoseDelay(const EngineCore &c) { return c.pose_delay_; }
  static const Solver &solver(const EngineCore &c) { return c.solver_; }
  static const PoseHistory &poses(const EngineCore &c) { return c.poses_; }
  // A copy of the clock mapping (headset clock to service clock).
  static ClockSync Clock(const EngineCore &c) { return c.clock_; }
  // The solver's robust fit (GATE, no prior, equal weights by time) of the rays O, D (bright sightings) from x0, run
  // twice.
  static bool FitRays(const EngineCore &c, const std::vector<V3> &O, const std::vector<V3> &D, const X4 &x0,
                      const std::vector<V3> &S, const std::vector<V3> &Z, X4 &out, bool &cond);
};

}  // namespace lhsync
