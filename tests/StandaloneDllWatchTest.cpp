#include "StandaloneDllWatch.h"
#include <cstdio>
static qlhs::ExternalLoadFence* observedFence;
extern "C" __declspec(dllexport) BOOL TestNotificationHasRun() { return observedFence && observedFence->Stopped(); }
static bool effectsEnabled = true;
static void Disable() noexcept { effectsEnabled = false; }
int main(int argc, char** argv) {
  if (argc != 2) return 1;
  qlhs::ExternalLoadFence fence;
  observedFence = &fence;
  qlhs::StandaloneWatchContext watch{&fence, &Disable};
  if (!qlhs::WatchDllLoads(&watch)) return 1;
  auto dll = LoadLibraryA(argv[1]);
  if (!dll || !fence.Stopped() || effectsEnabled) return 1;
  if (fence.CommitIfRunning([] { effectsEnabled = true; })) return 1;
  FreeLibrary(dll);
  if (!fence.Stopped()) return 1; // Unload cannot resurrect the embedded publisher.
  std::puts("Windows standalone DLL notification passed");
  // Unregister while the stack context is still alive (production retains it).
  using Unregister = LONG (NTAPI*)(void*);
  auto unreg = reinterpret_cast<Unregister>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "LdrUnregisterDllNotification"));
  if (!unreg || unreg(watch.cookie) < 0) return 1;
}
