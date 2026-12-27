#include <windows.h>

#include <mutex>
#include <thread>

#include "platform/clock.h"
#include "platform/process.h"
#include "platform/run.h"
#include "platform/win/wide.h"

namespace lhsync {
namespace platform {

RunResult RunProcess(const std::string &exe, const std::vector<std::string> &args, double timeout_s,
                     size_t max_output) {
  RunResult r;
  SECURITY_ATTRIBUTES sa{};
  sa.nLength = sizeof sa;
  sa.bInheritHandle = TRUE;
  HANDLE out_read = nullptr, out_write = nullptr;
  if (!CreatePipe(&out_read, &out_write, &sa, 0)) {
    r.error = win::ErrorText("CreatePipe", GetLastError());
    return r;
  }
  SetHandleInformation(out_read, HANDLE_FLAG_INHERIT, 0);
  HANDLE in_null = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, nullptr);

  std::wstring wexe = win::Wide(exe);
  std::wstring cmd = win::Wide(QuoteCommandLine(exe, args));
  STARTUPINFOEXW si{};
  si.StartupInfo.cb = sizeof si;
  si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
  si.StartupInfo.hStdInput = in_null;
  si.StartupInfo.hStdOutput = out_write;
  si.StartupInfo.hStdError = out_write;

  // Only the three standard handles are inherited.
  HANDLE inherit[2] = {out_write, in_null};
  DWORD n_inherit = in_null != INVALID_HANDLE_VALUE ? 2 : 1;
  SIZE_T attr_size = 0;
  InitializeProcThreadAttributeList(nullptr, 1, 0, &attr_size);
  std::vector<char> attr_buf(attr_size);
  si.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attr_buf.data());
  bool attr_ok = InitializeProcThreadAttributeList(si.lpAttributeList, 1, 0, &attr_size) &&
                 UpdateProcThreadAttribute(si.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inherit,
                                           n_inherit * sizeof(HANDLE), nullptr, nullptr);

  PROCESS_INFORMATION pi{};
  BOOL ok = CreateProcessW(wexe.c_str(), &cmd[0], nullptr, nullptr, TRUE,
                           CREATE_NO_WINDOW | (attr_ok ? EXTENDED_STARTUPINFO_PRESENT : 0), nullptr, nullptr,
                           &si.StartupInfo, &pi);
  DWORD create_error = GetLastError();
  if (attr_ok) DeleteProcThreadAttributeList(si.lpAttributeList);
  CloseHandle(out_write);
  if (in_null != INVALID_HANDLE_VALUE) CloseHandle(in_null);
  if (!ok) {
    CloseHandle(out_read);
    r.error = win::ErrorText("CreateProcess", create_error);
    return r;
  }
  r.started = true;
  CloseHandle(pi.hThread);

  std::mutex mu;
  std::string output;
  std::thread reader([&] {
    char buf[4096];
    DWORD n = 0;
    while (ReadFile(out_read, buf, sizeof buf, &n, nullptr) && n > 0) {
      std::lock_guard<std::mutex> lock(mu);
      size_t room = output.size() < max_output ? max_output - output.size() : 0;
      output.append(buf, n < room ? n : room);
    }
  });

  DWORD w = WaitForSingleObject(pi.hProcess, win::TimeoutMs(timeout_s));
  if (w != WAIT_OBJECT_0) {
    TerminateProcess(pi.hProcess, 1);
    WaitForSingleObject(pi.hProcess, 5000);
    r.timed_out = true;
  } else {
    DWORD code = 0;
    GetExitCodeProcess(pi.hProcess, &code);
    r.exit_code = (int)code;
  }
  CloseHandle(pi.hProcess);
  // A grandchild that holds the pipe open keeps the reader blocked: the read end is closed after 2 s.
  double end = MonotonicSeconds() + 2.0;
  while (true) {
    DWORD avail = 0;
    if (!PeekNamedPipe(out_read, nullptr, 0, nullptr, &avail, nullptr)) break;
    if (MonotonicSeconds() > end) {
      CancelSynchronousIo(reader.native_handle());
      break;
    }
    SleepMs(10);
  }
  reader.join();
  CloseHandle(out_read);
  r.output = output;
  return r;
}

bool StartConsoleScript(const std::string &script, const std::string &working_dir, std::string *error) {
  wchar_t sys[MAX_PATH];
  UINT n = GetSystemDirectoryW(sys, MAX_PATH);
  if (n == 0 || n >= MAX_PATH) {
    win::SetError(error, "GetSystemDirectory", GetLastError());
    return false;
  }
  std::wstring exe = std::wstring(sys, n) + L"\\cmd.exe";
  std::wstring cmd = L"\"" + exe + L"\" /s /c \"" + win::Wide(script) + L" & pause\"";
  std::wstring dir = win::Wide(working_dir);
  STARTUPINFOW si{};
  si.cb = sizeof si;
  PROCESS_INFORMATION pi{};
  if (!CreateProcessW(exe.c_str(), &cmd[0], nullptr, nullptr, FALSE, CREATE_NEW_CONSOLE, nullptr,
                      dir.empty() ? nullptr : dir.c_str(), &si, &pi)) {
    win::SetError(error, "CreateProcess", GetLastError());
    return false;
  }
  CloseHandle(pi.hThread);
  CloseHandle(pi.hProcess);
  return true;
}

std::string FindInPath(const std::string &name) {
  DWORD n = GetEnvironmentVariableW(L"PATH", nullptr, 0);
  if (n == 0) return std::string();
  std::wstring path((size_t)n, L'\0');
  path.resize(GetEnvironmentVariableW(L"PATH", &path[0], n));
  std::wstring file = win::Wide(name);
  if (file.find(L'.') == std::wstring::npos) file += L".exe";
  size_t start = 0;
  while (start <= path.size()) {
    size_t end = path.find(L';', start);
    if (end == std::wstring::npos) end = path.size();
    std::wstring dir = path.substr(start, end - start);
    start = end + 1;
    if (dir.size() >= 2 && dir.front() == L'"' && dir.back() == L'"') dir = dir.substr(1, dir.size() - 2);
    if (dir.empty()) continue;
    if (dir.back() != L'\\' && dir.back() != L'/') dir += L'\\';
    std::wstring full = dir + file;
    DWORD attr = GetFileAttributesW(full.c_str());
    if (attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY)) return win::Utf8(full);
  }
  return std::string();
}

}  // namespace platform
}  // namespace lhsync
