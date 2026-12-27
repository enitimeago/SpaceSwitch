#include <windows.h>
#include <shellapi.h>
#include <tlhelp32.h>

#include "platform/process.h"
#include "platform/win/wide.h"

namespace lhsync {
namespace platform {

Pid CurrentPid() { return (Pid)GetCurrentProcessId(); }

bool ProcessAlive(Pid pid) {
  if (pid <= 0 || pid > 0xFFFFFFFFll) return false;
  HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, (DWORD)pid);
  if (!h) return GetLastError() == ERROR_ACCESS_DENIED;
  bool alive = WaitForSingleObject(h, 0) == WAIT_TIMEOUT;
  CloseHandle(h);
  return alive;
}

bool ProcessRunning(const std::string &image_name) {
  std::wstring want = win::Wide(image_name);
  if (want.empty()) return false;
  HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
  if (snap == INVALID_HANDLE_VALUE) return false;
  PROCESSENTRY32W e{};
  e.dwSize = sizeof e;
  bool found = false;
  for (BOOL ok = Process32FirstW(snap, &e); ok && !found; ok = Process32NextW(snap, &e))
    found = _wcsicmp(e.szExeFile, want.c_str()) == 0;
  CloseHandle(snap);
  return found;
}

bool StartDetached(const std::string &exe, const std::vector<std::string> &args, const std::string &working_dir,
                   Pid *pid, std::string *error) {
  std::wstring wexe = win::Wide(exe);
  std::wstring cmd = win::Wide(QuoteCommandLine(exe, args));
  std::wstring dir = win::Wide(working_dir);
  if (dir.empty()) {
    size_t s = wexe.find_last_of(L"\\/");
    if (s != std::wstring::npos) dir = wexe.substr(0, s);
  }
  STARTUPINFOW si{};
  si.cb = sizeof si;
  PROCESS_INFORMATION pi{};
  if (!CreateProcessW(wexe.c_str(), &cmd[0], nullptr, nullptr, FALSE, CREATE_NO_WINDOW | DETACHED_PROCESS, nullptr,
                      dir.empty() ? nullptr : dir.c_str(), &si, &pi)) {
    win::SetError(error, "CreateProcess", GetLastError());
    return false;
  }
  if (pid) *pid = (Pid)pi.dwProcessId;
  CloseHandle(pi.hThread);
  CloseHandle(pi.hProcess);
  return true;
}

bool WaitProcessExit(Pid pid, double timeout_s) {
  if (pid <= 0 || pid > 0xFFFFFFFFll) return true;
  HANDLE h = OpenProcess(SYNCHRONIZE, FALSE, (DWORD)pid);
  if (!h) {
    if (GetLastError() != ERROR_ACCESS_DENIED) return true;
    // No SYNCHRONIZE right: poll every 100 ms.
    ULONGLONG end = GetTickCount64() + (ULONGLONG)(timeout_s < 0 ? 0 : timeout_s * 1000.0);
    while (ProcessAlive(pid)) {
      if (timeout_s >= 0 && GetTickCount64() >= end) return false;
      Sleep(100);
    }
    return true;
  }
  DWORD r = WaitForSingleObject(h, win::TimeoutMs(timeout_s));
  CloseHandle(h);
  return r == WAIT_OBJECT_0;
}

bool OpenWithSystem(const std::string &path_or_url) {
  HINSTANCE r = ShellExecuteW(nullptr, L"open", win::Wide(path_or_url).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
  return (INT_PTR)r > 32;
}

}  // namespace platform
}  // namespace lhsync
