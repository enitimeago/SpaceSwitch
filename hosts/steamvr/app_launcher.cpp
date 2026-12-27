#include "hosts/steamvr/app_launcher.h"

#ifdef _WIN32
#include <windows.h>
#else
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

#include <cstddef>
#include <cerrno>
#include <cstring>
#endif

#include <string>
#include <vector>

#include "platform/paths.h"
#include "platform/process.h"
#include "platform/single_instance.h"

namespace lhsync {

namespace {
#ifdef _WIN32
const char kAppFile[] = "LHSync.exe";
const char kSep[] = "\\";

bool FileExists(const std::string &path) {
  int n = MultiByteToWideChar(CP_UTF8, 0, path.c_str(), -1, nullptr, 0);
  if (n <= 0) return false;
  std::wstring w((size_t)n, L'\0');
  MultiByteToWideChar(CP_UTF8, 0, path.c_str(), -1, &w[0], n);
  DWORD a = GetFileAttributesW(w.c_str());
  return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}
#else
const char kAppFile[] = "lhsync";
const char kSep[] = "/";

bool FileExists(const std::string &path) {
  struct stat st;
  return stat(path.c_str(), &st) == 0 && S_ISREG(st.st_mode);
}
#endif
}  // namespace

#ifdef _WIN32
bool AppRunning() {
  std::string name = "Local\\" + platform::AppInstanceName();
  std::wstring w(name.begin(), name.end());
  HANDLE m = OpenMutexW(SYNCHRONIZE, FALSE, w.c_str());
  if (!m) return false;
  CloseHandle(m);
  return true;
}
#else
// The app holds the abstract socket named AppInstanceName().
bool AppRunning() {
  std::string name = platform::AppInstanceName();
  sockaddr_un a;
  std::memset(&a, 0, sizeof a);
  a.sun_family = AF_UNIX;
  if (name.empty() || name.size() + 1 > sizeof a.sun_path) return false;
  std::memcpy(a.sun_path + 1, name.data(), name.size());
  socklen_t len = (socklen_t)(offsetof(sockaddr_un, sun_path) + 1 + name.size());
  int s = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
  if (s < 0) return false;
  bool held = bind(s, (sockaddr *)&a, len) != 0 && errno == EADDRINUSE;
  close(s);
  return held;
}
#endif

AppLauncher::Result AppLauncher::Start(std::string *detail) {
  if (tried_.exchange(true)) return Result::Done;
  if (AppRunning()) return Result::Running;
  std::string exe = platform::ModuleDir() + kSep + kAppFile;
  if (!FileExists(exe)) {
    if (detail) *detail = platform::LogPath(exe);
    return Result::Missing;
  }
  std::vector<std::string> args = {"--server", std::to_string((long long)platform::CurrentPid())};
  std::string error;
  if (!platform::StartDetached(exe, args, "", nullptr, &error)) {
    if (detail) *detail = error;
    return Result::Failed;
  }
  return Result::Started;
}

const char *AppLauncher::ResultName(Result r) {
  switch (r) {
    case Result::Started: return "started";
    case Result::Running: return "running";
    case Result::Missing: return "missing";
    case Result::Failed: return "failed";
    default: return "done";
  }
}

}  // namespace lhsync
