#include "StandaloneDllWatch.h"
#include <cstdio>
static qlhs::ExternalLoadFence* observedFence;
extern "C" __declspec(dllexport) BOOL TestNotificationHasRun() { return observedFence && observedFence->Stopped(); }
static bool effectsEnabled = true;
static void Disable() noexcept { effectsEnabled = false; }
// Upstream SpaceSync's DLL stops the fence too, and is reported as upstream; QuestLHSync's and LHSync's are not.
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
static bool StandaloneStops(const char* path) {
  qlhs::ExternalLoadFence fence;
  observedFence = &fence;
  std::atomic<bool> upstream{false};
  qlhs::StandaloneWatchContext watch{&fence, &Disable, nullptr, &upstream};
  if (!qlhs::WatchDllLoads(&watch)) return false;
  effectsEnabled = true;
  if (qlhs::StandaloneCameraDllPresent()) return false;
  auto dll = LoadLibraryA(path);
  bool ok = dll && fence.Stopped() && !effectsEnabled && !upstream.load() && qlhs::StandaloneCameraDllPresent();
  if (fence.CommitIfRunning([] { effectsEnabled = true; })) ok = false;
  if (dll) FreeLibrary(dll);
  if (!fence.Stopped()) ok = false; // Unload cannot resurrect the embedded publisher.
  // Unregister while the stack context is still alive (production retains it).
  using Unregister = LONG (NTAPI*)(void*);
  auto unreg = reinterpret_cast<Unregister>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "LdrUnregisterDllNotification"));
  return unreg && unreg(watch.cookie) >= 0 && ok;
}
int main(int argc, char** argv) {
  if (argc != 4) return 1;
  if (!StandaloneStops(argv[1])) return 1;
  std::puts("Windows standalone QuestLHSync DLL notification passed");
  if (!StandaloneStops(argv[2])) return 1;
  std::puts("Windows standalone LHSync DLL notification passed");
  if (!UpstreamStops(argv[3])) return 1;
  std::puts("Windows upstream SpaceSync DLL notification passed");
}
