#include "QuestLHSyncInstallation.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>
namespace fs = std::filesystem;
void check(bool value) { if (!value) std::exit(1); }
void write(const fs::path& p, const std::string& s) {
  fs::create_directories(p.parent_path()); std::ofstream(p) << s;
}
void testDriver(const std::string& name) {
  const std::string manifest = "{\"name\":\"" + name + "\"}", dll = "bin/win64/driver_" + name + ".dll";
  // Only synthetic registration/manifests; never load an engine or touch learned state.
  auto scratch = fs::temp_directory_path() / ("qlhs-install-test-" + name + "-" +
    std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
  auto runtime = scratch / "runtime", external = scratch / "unrelated-folder-name";
  fs::create_directories(runtime / "drivers");
  auto registration = scratch / "openvrpaths.vrpath";
  write(registration, "{\"runtime\":[\"" + runtime.generic_string() +
    "\"],\"external_drivers\":[\"" + external.generic_string() + "\"]}");
  check(qlhs::InspectRegistration(registration) == qlhs::InitReason::Running);
  write(external / "driver.vrdrivermanifest", manifest);
  check(qlhs::InspectRegistration(registration) == qlhs::InitReason::Running); // Missing DLL.
  write(external / dll, "synthetic");
  check(qlhs::InspectRegistration(registration) == qlhs::InitReason::Installed);
  write(external / "driver.vrdrivermanifest", "{\"name\":\"other\"}");
  check(qlhs::InspectRegistration(registration) == qlhs::InitReason::Running);
  auto builtin = runtime / "drivers/arbitrary";
  write(builtin / "driver.vrdrivermanifest", manifest);
  write(builtin / dll, "synthetic");
  check(qlhs::InspectRegistration(registration) == qlhs::InitReason::Installed);
  write(registration, "broken");
  check(qlhs::InspectRegistration(registration) == qlhs::InitReason::Unreadable);
}
int main() {
  testDriver("questlhsync");
  testDriver("lhsync");
  std::puts("installation detection scratch tests passed");
}
