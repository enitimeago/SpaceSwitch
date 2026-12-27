// Magisk module install over adb: root check, install, start.
#pragma once
#include <string>
#include <vector>

#include "app/setup/adb.h"

namespace lhsync {
namespace setup {

// Path the module file is pushed to on the headset.
constexpr const char *kPushPath = "/sdcard/Download/LHSync-part.zip";

// Shell commands of each step.
std::string RootCheckCommand();                               // su -c id
std::string InstallCommand(const std::string &path);          // su -c 'magisk --install-module <path>'
std::string RemoveCommand(const std::string &path);           // rm -f <path>
std::string StartCommand(const std::string &module_id);       // setsid sh .../service.sh
// su -c 'cat /data/adb/modules/<id>/module.prop' (pending true: modules_update, where an install waits for a restart)
std::string ModulePropCommand(const std::string &module_id, bool pending = false);
std::string PidofCommand();                                   // su -c 'pidof lhsyncd'

// Version of a module.prop text ("version=v2.0.0" -> "2.0.0"); empty when absent.
std::string ModulePropVersion(const std::string &text);

// true when su runs as uid 0.
bool CheckRoot(const Adb &adb, const std::string &serial);
// Installed version: module_id in modules_update, else module_id in modules, else the first module of `replaces` in
// modules.
std::string InstalledVersion(const Adb &adb, const std::string &serial, const std::string &module_id,
                             const std::vector<std::string> &replaces);

struct InstallResult {
  bool ok = false;
  int exit_code = 0;   // exit code of the failed command; -1 when it did not start or ran past its limit
  std::string output;  // last output line of the failed command
};
// Push, install with Magisk, remove the pushed file.
InstallResult InstallModule(const Adb &adb, const std::string &serial, const std::string &file, double timeout_s);
// Starts the module's service.sh from modules_update. false when the command fails.
bool StartModule(const Adb &adb, const std::string &serial, const std::string &module_id);
// true when lhsyncd runs.
bool DaemonRunning(const Adb &adb, const std::string &serial);

}  // namespace setup
}  // namespace lhsync
