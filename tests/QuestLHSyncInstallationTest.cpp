#include "QuestLHSyncInstallation.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>
namespace fs = std::filesystem;
void check(bool value) { if (!value) std::exit(1); }
void write(const fs::path& p, const std::string& s) {
  fs::create_directories(p.parent_path()); std::ofstream(p) << s;
}
int main() {
  // Only synthetic registration/manifests; never load an engine or touch learned state.
  auto scratch = fs::temp_directory_path() / ("qlhs-install-test-" +
    std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
  auto runtime = scratch / "runtime", external = scratch / "unrelated-folder-name";
  fs::create_directories(runtime / "drivers");
  auto registration = scratch / "openvrpaths.vrpath";
  write(registration, "{\"runtime\":[\"" + runtime.generic_string() +
    "\"],\"external_drivers\":[\"" + external.generic_string() + "\"]}");
  check(qlhs::InspectRegistration(registration) == qlhs::InitReason::Running);
  write(external / "driver.vrdrivermanifest", "{\"name\":\"questlhsync\"}");
  check(qlhs::InspectRegistration(registration) == qlhs::InitReason::Running); // Missing DLL.
  write(external / "bin/win64/driver_questlhsync.dll", "synthetic");
  check(qlhs::InspectRegistration(registration) == qlhs::InitReason::Installed);
  write(external / "driver.vrdrivermanifest", "{\"name\":\"other\"}");
  check(qlhs::InspectRegistration(registration) == qlhs::InitReason::Running);
  auto builtin = runtime / "drivers/arbitrary";
  write(builtin / "driver.vrdrivermanifest", "{\"name\":\"questlhsync\"}");
  write(builtin / "bin/win64/driver_questlhsync.dll", "synthetic");
  check(qlhs::InspectRegistration(registration) == qlhs::InitReason::Installed);
  write(registration, "broken");
  check(qlhs::InspectRegistration(registration) == qlhs::InitReason::Unreadable);
  std::puts("installation detection scratch tests passed");
}
