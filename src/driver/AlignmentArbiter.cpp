// SPDX-License-Identifier: AGPL-3.0-only
#include <windows.h>
#include "AlignmentArbiter.h"
#include "ExternalLoadFence.h"
#include "Logging.h"
#include "QuestLHSyncEmbedded.h"
#include "StandaloneDllWatch.h"
#include <atomic>

namespace qlhs { ExternalLoadFence externalFence; }

namespace alignment {
using qlhs::externalFence;
namespace {
std::atomic<Method> method{Method::Automatic};
std::atomic<bool> profilePending{false};
std::atomic<bool> upstreamLoaded{false};
std::atomic<bool> upstreamLogged{false};
std::atomic<bool> standaloneLoaded{false};
}
void SetMethod(Method value) { method = value; }
void SetProfilePending(bool pending) {
 profilePending = pending;
 // Wait for any in-progress effect enable, then disable. EngineEnabled also
 // rechecks CurrentOwner under the engine lock, rejecting stale worker requests.
 if (pending) qlhs::DisableEffects();
}
Owner CurrentOwner() {
 if (ExternalLoaded()) return Owner::External;
 const auto cameras = qlhs::State();
 return GateProfile(Decide({cameras.available, false, method.load(), cameras.connecting, cameras.hiding, cameras.holding}),
                    profilePending.load());
}
Yield CurrentYield() {
  // Checked first and latched, so a fence stopped for upstream never reads as standalone QuestLHSync.
  if (upstreamLoaded.load(std::memory_order_acquire) || GetModuleHandleW(UPSTREAM_DRIVER_DLL_W)) {
    externalFence.Stop([] { qlhs::EngineStopEffects(); });
    upstreamLoaded.store(true, std::memory_order_release);
    if (!upstreamLogged.exchange(true))
      LOG("Upstream SpaceSync driver loaded: " BRAND_NAME " leaves every pose alone this session; uninstall SpaceSync and restart SteamVR");
    return Yield::UpstreamSpaceSync;
  }
  // The stopped fence is the latch here.
  if (externalFence.Stopped() || qlhs::StandaloneCameraDllPresent()) {
    externalFence.Stop([] { qlhs::EngineStopEffects(); });
    if (!standaloneLoaded.exchange(true))
      LOG("QuestLHSync embedded: standalone QuestLHSync or LHSync DLL loaded; internal alignment and status publication stopped");
    return Yield::StandaloneQuestLHSync;
  }
  return Yield::None;
}
bool ExternalLoaded() { return CurrentYield() != Yield::None; }
bool StandaloneQuestLHSyncLoaded() {
  CurrentYield(); // looks for it
  return standaloneLoaded;
}
bool WatchForOtherDrivers() {
  static qlhs::StandaloneWatchContext watch{&externalFence, &qlhs::EngineStopEffects, nullptr, &upstreamLoaded};
  return qlhs::WatchDllLoads(&watch);
}
}
