// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include <windows.h>
#include <winternl.h>
#include "ExternalLoadFence.h"
#include "Brand.h"
#include <atomic>
namespace qlhs {
// Context and callback code must remain alive until process exit.
// upstream, when set, is raised before the fence stops for upstream SpaceSync's driver DLL.
struct StandaloneWatchContext { ExternalLoadFence* fence; void (*disable)() noexcept; void* cookie = nullptr; std::atomic<bool>* upstream = nullptr; };
template<size_t N> inline bool DllNameIs(const UNICODE_STRING& name, const wchar_t (&target)[N]) noexcept {
  if (name.Length != (N - 1) * sizeof(wchar_t)) return false;
  for (unsigned i = 0; i < N - 1; ++i) {
    wchar_t c = name.Buffer[i];
    if (c >= L'A' && c <= L'Z') c += L'a' - L'A';
    if (c != target[i]) return false;
  }
  return true;
}
// Called before the new DLL's entry point, and hence before its provider Init.
struct NotificationData {
  ULONG flags; const UNICODE_STRING *fullName, *baseName; void *base; ULONG size;
};
inline void CALLBACK StandaloneDllLoaded(ULONG why, const NotificationData* data, void* context) noexcept {
  if (why != 1 || !data || !data->baseName) return;
  // No logging, allocation, mutexes, or loader calls from the notification.
  auto* watch = static_cast<StandaloneWatchContext*>(context);
  const auto& name = *data->baseName;
  if (DllNameIs(name, UPSTREAM_DRIVER_DLL_W)) {
    if (watch->upstream) watch->upstream->store(true, std::memory_order_release);
  } else if (!DllNameIs(name, L"driver_questlhsync.dll")) return;
  watch->fence->Stop(watch->disable);
}
inline bool WatchDllLoads(StandaloneWatchContext* watch) {
  using Register = LONG (NTAPI*)(ULONG, decltype(&StandaloneDllLoaded), void*, void**);
  auto reg = reinterpret_cast<Register>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "LdrRegisterDllNotification"));
  return reg && reg(0, &StandaloneDllLoaded, watch, &watch->cookie) >= 0;
}

}
