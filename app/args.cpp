#include "app/args.h"

#include <cstdio>
#include <cstdlib>

#include "app/setup/payload.h"
#include "core/util/files.h"
#include "core/util/version.h"
#include "platform/endpoint.h"

namespace lhsync {

bool ParseAppArgs(int argc, char **argv, bool write_icon, AppArgs &a) {
  for (int i = 1; i < argc; i++) {
    std::string s = argv[i];
    auto value = [&](std::string &out) {
      if (i + 1 >= argc) return false;
      out = argv[++i];
      return true;
    };
    std::string v;
    if (s == "--exit-after-ms") {
      if (!value(v)) return false;
      a.exit_after_ms = std::atoi(v.c_str());
      continue;
    }
    if (!a.mode.empty()) return false;
    if (s == "--server") {
      if (!value(v)) return false;
      a.server_pid = (platform::Pid)std::atoll(v.c_str());
      if (a.server_pid <= 0) return false;
      a.mode = "server";
    } else if (s == "--modules" || s == "--version") {
      a.mode = s.substr(2);
    } else if (s == "--preview" || s == "--fixture" || (write_icon && s == "--write-icon")) {
      if (!value(a.value)) return false;
      a.mode = s.substr(2);
    } else {
      return false;
    }
  }
  return true;
}

int AppUsage(const char *exe, bool write_icon) {
  std::fprintf(stderr, "usage: %s [--server <pid>]\n", exe);
  std::fprintf(stderr, "       %s --modules\n", exe);
  std::fprintf(stderr, "       %s --preview <folder>\n", exe);
  std::fprintf(stderr, "       %s --fixture <status.json>\n", exe);
  if (write_icon) std::fprintf(stderr, "       %s --write-icon <file.ico>\n", exe);
  std::fprintf(stderr, "       %s --version\n", exe);
  return 2;
}

bool LoadFixtureFile(const std::string &path, pages::PageModel &model) {
  std::string text;
  if (!ReadFile(path, text)) {
    std::fprintf(stderr, "cannot read %s\n", path.c_str());
    return false;
  }
  model.app_version = LHSYNC_VERSION;
  if (!pages::LoadFixture(text, model)) {
    std::fprintf(stderr, "%s holds no status message\n", path.c_str());
    return false;
  }
  return true;
}

ServiceHost::Options AppHostOptions(const std::string &payload_root) {
  ServiceHost::Options o;
  o.app_version = LHSYNC_VERSION;
  o.endpoint = platform::ControlEndpointName();
  o.setup.adb_exe = setup::FindAdb(payload_root);
  o.setup.builtin = setup::BuiltinModulesAt(payload_root, LHSYNC_VERSION);
  o.setup.modules_dir = setup::ModulesDir();
  return o;
}

}  // namespace lhsync
