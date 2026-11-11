// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include <windows.h>
#include <winternl.h>
#include "ExternalLoadFence.h"
namespace qlhs {
// Context and callback code must remain alive until process exit.
struct StandaloneWatchContext { ExternalLoadFence* fence; void (*disable)() noexcept; void* cookie = nullptr; };
// Called before the new DLL's entry point, and hence before its provider Init.
struct NotificationData {
  ULONG flags; const UNICODE_STRING *fullName, *baseName; void *base; ULONG size;
};
inline void CALLBACK StandaloneDllLoaded(ULONG why, const NotificationData* data, void* context) noexcept {
  if (why != 1 || !data || !data->baseName) return;
  constexpr wchar_t target[] = L"driver_questlhsync.dll";
  const auto& name = *data->baseName;
  if (name.Length != sizeof(target) - sizeof(wchar_t)) return;
  for (unsigned i = 0; i < name.Length / sizeof(wchar_t); ++i) {
    wchar_t c = name.Buffer[i];
    if (c >= L'A' && c <= L'Z') c += L'a' - L'A';
    if (c != target[i]) return;
  }
  // No logging, allocation, mutexes, or loader calls from the notification.
  auto* watch = static_cast<StandaloneWatchContext*>(context);
  watch->fence->Stop(watch->disable);
}
inline bool WatchDllLoads(StandaloneWatchContext* watch) {
  using Register = LONG (NTAPI*)(ULONG, decltype(&StandaloneDllLoaded), void*, void**);
  auto reg = reinterpret_cast<Register>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "LdrRegisterDllNotification"));
  return reg && reg(0, &StandaloneDllLoaded, watch, &watch->cookie) >= 0;
}

}
