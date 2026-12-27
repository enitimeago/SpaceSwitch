// UTF-8 and UTF-16 conversion and Win32 error text. Internal to platform/win.
#pragma once
#include <windows.h>

#include <string>

namespace lhsync {
namespace platform {
namespace win {

inline std::wstring Wide(const std::string &s) {
  if (s.empty()) return std::wstring();
  int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
  std::wstring w((size_t)n, L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &w[0], n);
  return w;
}

inline std::string Utf8(const std::wstring &w) {
  if (w.empty()) return std::string();
  int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
  std::string s((size_t)n, '\0');
  WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), &s[0], n, nullptr, nullptr);
  return s;
}

inline std::string ErrorText(const char *what, DWORD code) { return std::string(what) + " failed (error " + std::to_string(code) + ")"; }

inline void SetError(std::string *error, const char *what, DWORD code) {
  if (error) *error = ErrorText(what, code);
}

// Milliseconds for a wait of timeout_s seconds; negative is INFINITE.
inline DWORD TimeoutMs(double timeout_s) {
  if (timeout_s < 0) return INFINITE;
  double ms = timeout_s * 1000.0;
  if (ms > 4.0e9) return INFINITE - 1;
  return (DWORD)(ms + 0.5);
}

}  // namespace win
}  // namespace platform
}  // namespace lhsync
