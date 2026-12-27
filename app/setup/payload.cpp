#include "app/setup/payload.h"

#include <filesystem>
#include <system_error>

#include "core/rig/registry.h"
#include "core/util/strings.h"
#include "platform/paths.h"
#include "platform/run.h"

namespace lhsync {
namespace setup {

namespace fs = std::filesystem;

namespace {

std::string Utf8(const fs::path &p) { return p.u8string(); }

}  // namespace

std::string FindPayloadRoot(const std::string &exe_dir) {
  if (exe_dir.empty()) return std::string();
  std::error_code ec;
  fs::path p = fs::u8path(exe_dir);
  p = p.lexically_normal();
  if (!p.has_filename()) p = p.parent_path();
  for (int level = 1; level <= 4; level++) {
    fs::path parent = p.parent_path();
    if (parent.empty() || parent == p) break;
    p = parent;
    if (fs::is_directory(p / "headset-parts", ec)) return Utf8(p);
  }
  return std::string();
}

std::string PartsDir(const std::string &root) {
  if (root.empty()) return std::string();
  return Utf8(fs::u8path(root) / "headset-parts");
}

std::vector<Module> BuiltinModulesAt(const std::string &root, const std::string &version) {
  size_t n = 0;
  const HeadsetManifest *list = HeadsetManifests(&n);
  std::vector<Module> out = BuiltinModules(list, n, version);
  std::string dir = PartsDir(root);
  for (Module &m : out) m.dir = dir;
  return out;
}

std::string ModulesDir() {
  std::string data = platform::DataDir();
  return data.empty() ? std::string() : JoinPath(data, "modules");
}

std::string FindAdb(const std::string &root) {
#ifdef _WIN32
  if (root.empty()) return std::string();
  std::error_code ec;
  fs::path adb = fs::u8path(root) / "adb" / "adb.exe";
  return fs::is_regular_file(adb, ec) ? Utf8(adb) : std::string();
#else
  (void)root;
  return platform::FindInPath("adb");
#endif
}

}  // namespace setup
}  // namespace lhsync
