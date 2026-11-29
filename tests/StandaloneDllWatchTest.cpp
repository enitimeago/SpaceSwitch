#include "StandaloneDllWatch.h"
#include <cstdio>
static qlhs::ExternalLoadFence* observedFence;
extern "C" __declspec(dllexport) BOOL TestNotificationHasRun() { return observedFence && observedFence->Stopped(); }
static bool effectsEnabled = true;
static void Disable() noexcept { effectsEnabled = false; }
// Upstream SpaceSync's DLL stops the fence too, and is reported as upstream; QuestLHSync's is not.
static bool UpstreamStops(const char* path) {
  qlhs::ExternalLoadFence fence;
  observedFence = &fence;
  std::atomic<bool> upstream{false};
  qlhs::StandaloneWatchContext watch{&fence, &Disable, nullptr, &upstream};
  if (!qlhs::WatchDllLoads(&watch)) return false;
  effectsEnabled = true;
  auto dll = LoadLibraryA(path);
  bool ok = dll && fence.Stopped() && !effectsEnabled && upstream.load();
  if (dll) FreeLibrary(dll);
  using Unregister = LONG (NTAPI*)(void*);
  auto unreg = reinterpret_cast<Unregister>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "LdrUnregisterDllNotification"));
  return ok && unreg && unreg(watch.cookie) >= 0;
}
int main(int argc, char** argv) {
  if (argc != 3) return 1;
  if (!UpstreamStops(argv[2])) return 1;
  std::puts("Windows upstream SpaceSync DLL notification passed");
  qlhs::ExternalLoadFence fence;
  observedFence = &fence;
  std::atomic<bool> upstream{false};
  qlhs::StandaloneWatchContext watch{&fence, &Disable, nullptr, &upstream};
  if (!qlhs::WatchDllLoads(&watch)) return 1;
  auto dll = LoadLibraryA(argv[1]);
  if (!dll || !fence.Stopped() || effectsEnabled || upstream.load()) return 1;
  if (fence.CommitIfRunning([] { effectsEnabled = true; })) return 1;
  FreeLibrary(dll);
  if (!fence.Stopped()) return 1; // Unload cannot resurrect the embedded publisher.
  std::puts("Windows standalone DLL notification passed");
  // Unregister while the stack context is still alive (production retains it).
  using Unregister = LONG (NTAPI*)(void*);
  auto unreg = reinterpret_cast<Unregister>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "LdrUnregisterDllNotification"));
  if (!unreg || unreg(watch.cookie) < 0) return 1;
}
