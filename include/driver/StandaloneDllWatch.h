// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include <windows.h>
#include <winternl.h>
#include "ExternalLoadFence.h"
#include "StandaloneCameraDrivers.h"
#include "Brand.h"
#include <atomic>
#include <string_view>
namespace qlhs {
// Context and callback code must remain alive until process exit.
// upstream, when set, is raised before the fence stops for upstream SpaceSync's driver DLL.
struct StandaloneWatchContext { ExternalLoadFence* fence; void (*disable)() noexcept; void* cookie = nullptr; std::atomic<bool>* upstream = nullptr; };
// target: lower case.
inline bool DllNameIs(const UNICODE_STRING& name, std::wstring_view target) noexcept {
  if (name.Length != target.size() * sizeof(wchar_t)) return false;
  for (size_t i = 0; i < target.size(); ++i) {
    wchar_t c = name.Buffer[i];
    if (c >= L'A' && c <= L'Z') c += L'a' - L'A';
    if (c != target[i]) return false;
  }
  return true;
}
inline bool IsStandaloneCameraDll(const UNICODE_STRING& name) noexcept {
  for (const auto& driver : StandaloneCameraDrivers)
    if (DllNameIs(name, driver.dll)) return true;
  return false;
}
inline bool StandaloneCameraDllPresent() noexcept {
  for (const auto& driver : StandaloneCameraDrivers)
    if (GetModuleHandleW(driver.dll)) return true;
  return false;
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
  } else if (!IsStandaloneCameraDll(name)) return;
  watch->fence->Stop(watch->disable);
}
inline bool WatchDllLoads(StandaloneWatchContext* watch) {
  using Register = LONG (NTAPI*)(ULONG, decltype(&StandaloneDllLoaded), void*, void**);
  auto reg = reinterpret_cast<Register>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "LdrRegisterDllNotification"));
  return reg && reg(0, &StandaloneDllLoaded, watch, &watch->cookie) >= 0;
}

}
