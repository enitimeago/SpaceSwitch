#include <windows.h>

#include <thread>

#include "platform/single_instance.h"
#include "platform/win/wide.h"

namespace lhsync {
namespace platform {

std::string AppInstanceName() { return "LHSync-app"; }

struct SingleInstance::Impl {
  HANDLE mutex = nullptr;
  HANDLE signal = nullptr;  // auto-reset event set by later instances
  HANDLE stop = nullptr;
  std::thread waiter;
};

SingleInstance::SingleInstance() : impl_(std::make_unique<Impl>()) {}
SingleInstance::~SingleInstance() { Release(); }

bool SingleInstance::Acquire(const std::string &name, std::function<void()> on_signal, std::string *error) {
  Release();
  Impl &d = *impl_;
  std::wstring base = L"Local\\" + win::Wide(name);
  HANDLE ev = CreateEventW(nullptr, FALSE, FALSE, (base + L"-signal").c_str());
  if (!ev) {
    win::SetError(error, "CreateEvent", GetLastError());
    return false;
  }
  HANDLE m = CreateMutexW(nullptr, FALSE, base.c_str());
  DWORD e = GetLastError();
  if (!m) {
    CloseHandle(ev);
    win::SetError(error, "CreateMutex", e);
    return false;
  }
  if (e == ERROR_ALREADY_EXISTS) {
    SetEvent(ev);
    CloseHandle(m);
    CloseHandle(ev);
    return false;
  }
  d.mutex = m;
  d.signal = ev;
  d.stop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
  HANDLE hs[2] = {d.stop, d.signal};
  d.waiter = std::thread([hs, on_signal] {
    for (;;) {
      DWORD r = WaitForMultipleObjects(2, hs, FALSE, INFINITE);
      if (r != WAIT_OBJECT_0 + 1) return;
      if (on_signal) on_signal();
    }
  });
  return true;
}

void SingleInstance::Release() {
  Impl &d = *impl_;
  if (d.waiter.joinable()) {
    SetEvent(d.stop);
    d.waiter.join();
  }
  if (d.stop) CloseHandle(d.stop);
  if (d.signal) CloseHandle(d.signal);
  if (d.mutex) CloseHandle(d.mutex);
  d.stop = d.signal = d.mutex = nullptr;
}

bool SingleInstance::held() const { return impl_->mutex != nullptr; }

}  // namespace platform
}  // namespace lhsync
