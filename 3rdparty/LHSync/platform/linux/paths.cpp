#include <dlfcn.h>
#include <pwd.h>
#include <unistd.h>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <system_error>
#include <vector>

#include "platform/paths.h"

namespace lhsync {
namespace platform {

namespace {

std::string Env(const char *name) {
  const char *v = getenv(name);
  return v && *v ? std::string(v) : std::string();
}

std::string Home() {
  std::string h = Env("HOME");
  if (!h.empty()) return h;
  if (passwd *pw = getpwuid(getuid()))
    if (pw->pw_dir) return pw->pw_dir;
  return std::string();
}

std::string AccountName() {
  if (passwd *pw = getpwuid(getuid()))
    if (pw->pw_name) return pw->pw_name;
  return Env("USER");
}

std::string Parent(const std::string &p) {
  size_t s = p.find_last_of('/');
  if (s == std::string::npos) return std::string();
  return s == 0 ? std::string("/") : p.substr(0, s);
}

void Anchor() {}

}  // namespace

std::string DataDir() {
  std::string x = Env("XDG_DATA_HOME");
  if (!x.empty()) return x + "/LHSync";
  std::string h = Home();
  if (h.empty()) return std::string();
  return h + "/.local/share/LHSync";
}

std::string DataDirLogName() { return "$XDG_DATA_HOME/LHSync"; }

bool CreateDirs(const std::string &path) {
  std::error_code ec;
  std::filesystem::create_directories(path, ec);
  return std::filesystem::is_directory(path, ec);
}

std::string ModuleDir() {
  Dl_info di{};
  if (dladdr((void *)&Anchor, &di) && di.dli_fname && di.dli_fname[0] == '/') return Parent(di.dli_fname);
  return ExecutableDir();
}

std::string ExecutableDir() {
  std::vector<char> buf(4096);
  for (;;) {
    ssize_t n = readlink("/proc/self/exe", buf.data(), buf.size());
    if (n < 0) return std::string();
    if ((size_t)n < buf.size()) return Parent(std::string(buf.data(), (size_t)n));
    buf.resize(buf.size() * 2);
  }
}

std::string OpenVrPathsFile() {
  std::string x = Env("XDG_CONFIG_HOME");
  if (!x.empty()) return x + "/openvr/openvrpaths.vrpath";
  std::string h = Home();
  if (h.empty()) return std::string();
  return h + "/.config/openvr/openvrpaths.vrpath";
}

std::string SteamVrConfigDir() {
  std::string file = OpenVrPathsFile();
  if (file.empty()) return std::string();
  std::ifstream f(file, std::ios::binary);
  if (!f) return std::string();
  std::string text((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
  return SteamVrConfigDirFromVrPaths(text);
}

std::string LogPath(const std::string &path) { return LogPathWith(path, DataDir(), std::string(), Home(), AccountName()); }

}  // namespace platform
}  // namespace lhsync
