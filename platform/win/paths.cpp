#include <windows.h>
#include <shlobj.h>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <system_error>
#include <vector>

#include "platform/paths.h"
#include "platform/win/wide.h"

namespace lhsync {
namespace platform {

namespace {

std::string KnownFolder(REFKNOWNFOLDERID id) {
  PWSTR p = nullptr;
  std::string out;
  if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &p)) && p) out = win::Utf8(p);
  CoTaskMemFree(p);
  return out;
}

std::string ModuleFolder(HMODULE mod) {
  std::vector<wchar_t> buf(MAX_PATH);
  for (;;) {
    DWORD n = GetModuleFileNameW(mod, buf.data(), (DWORD)buf.size());
    if (n == 0) return std::string();
    if (n < buf.size()) {
      std::wstring p(buf.data(), n);
      size_t s = p.find_last_of(L"\\/");
      return win::Utf8(s == std::wstring::npos ? std::wstring() : p.substr(0, s));
    }
    buf.resize(buf.size() * 2);
  }
}

std::string AccountName() {
  wchar_t b[257];
  DWORD n = 257;
  if (GetUserNameW(b, &n) && n > 1) return win::Utf8(std::wstring(b, n - 1));
  return std::string();
}

void Anchor() {}

}  // namespace

std::string DataDir() {
  std::string base = KnownFolder(FOLDERID_LocalAppData);
  if (base.empty()) return std::string();
  return base + "\\LHSync";
}

std::string DataDirLogName() { return "%LOCALAPPDATA%\\LHSync"; }

bool CreateDirs(const std::string &path) {
  std::error_code ec;
  std::filesystem::path p(win::Wide(path));
  std::filesystem::create_directories(p, ec);
  return std::filesystem::is_directory(p, ec);
}

std::string ModuleDir() {
  HMODULE mod = nullptr;
  if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                          (LPCWSTR)(void *)&Anchor, &mod))
    return ExecutableDir();
  return ModuleFolder(mod);
}

std::string ExecutableDir() { return ModuleFolder(nullptr); }

std::string OpenVrPathsFile() {
  std::string base = KnownFolder(FOLDERID_LocalAppData);
  if (base.empty()) return std::string();
  return base + "\\openvr\\openvrpaths.vrpath";
}

std::string SteamVrConfigDir() {
  std::string text;
  std::string file = OpenVrPathsFile();
  if (file.empty()) return std::string();
  std::ifstream f(std::filesystem::path(win::Wide(file)), std::ios::binary);
  if (!f) return std::string();
  text.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
  return SteamVrConfigDirFromVrPaths(text);
}

std::string LogPath(const std::string &path) {
  return LogPathWith(path, DataDir(), KnownFolder(FOLDERID_LocalAppData), KnownFolder(FOLDERID_Profile),
                     AccountName());
}

}  // namespace platform
}  // namespace lhsync
