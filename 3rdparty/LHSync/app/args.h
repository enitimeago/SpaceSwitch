// Command line, fixture file and service host options of the app's entry points (main.cpp, main_linux.cpp).
#pragma once
#include <string>

#include "app/pages/model.h"
#include "app/service_host.h"
#include "platform/process.h"

namespace lhsync {

struct AppArgs {
  std::string mode;  // "", server, modules, preview, fixture, write-icon, version
  std::string value;
  platform::Pid server_pid = 0;
  int exit_after_ms = 0;
};

// false on an unknown or incomplete argument. write_icon: --write-icon is accepted.
bool ParseAppArgs(int argc, char **argv, bool write_icon, AppArgs &a);
// Prints the usage to stderr and returns 2.
int AppUsage(const char *exe, bool write_icon);
// The page model of a --fixture file. false: the error went to stderr.
bool LoadFixtureFile(const std::string &path, pages::PageModel &model);
// Host options with the control endpoint, the adb, the built-in modules of the payload root and the modules folder.
ServiceHost::Options AppHostOptions(const std::string &payload_root);

}  // namespace lhsync
