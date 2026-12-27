#include "core/engine/probe.h"

namespace lhsync {

namespace {
thread_local EngineCore *g_last = nullptr;
}  // namespace

EngineCore *EngineProbe::Last() { return g_last; }

void EngineProbe::Register(EngineCore *core) { g_last = core; }

void EngineProbe::Unregister(EngineCore *core) {
  if (g_last == core) g_last = nullptr;
}

bool EngineProbe::FitRays(const EngineCore &c, const std::vector<V3> &O, const std::vector<V3> &D, const X4 &x0,
                          const std::vector<V3> &S, const std::vector<V3> &Z, X4 &out, bool &cond) {
  if (O.size() < 50 || O.size() != D.size()) return false;
  Rays r;
  r.T.assign(O.size(), 0.0);
  r.G.assign(O.size(), NAN);
  r.O = O;
  r.D = D;
  r.C.assign(O.size(), 0);
  r.B.assign(O.size(), 1);
  r.A.assign(O.size(), 0.0f);
  // Solver::Fit changes no member of the solver.
  Solver &s = const_cast<Solver &>(c.solver_);
  X4 x = x0;
  Solver::FitR f;
  for (int i = 0; i < 2; i++) {
    f = s.Fit(x, S, Z, r, 0.0, GATE, nullptr, nullptr, 180, nullptr, nullptr);
    if (!f.ok) return false;
    x = f.x;
  }
  out = x;
  cond = f.cond;
  return true;
}

}  // namespace lhsync
