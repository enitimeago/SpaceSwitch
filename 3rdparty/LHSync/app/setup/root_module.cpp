#include "app/setup/root_module.h"

#include "core/util/strings.h"

namespace lhsync {
namespace setup {

std::string RootCheckCommand() { return "su -c id"; }

std::string InstallCommand(const std::string &path) { return "su -c 'magisk --install-module " + path + "'"; }

std::string RemoveCommand(const std::string &path) { return "rm -f " + path; }

std::string StartCommand(const std::string &module_id) {
  return "su -c 'setsid sh /data/adb/modules_update/" + module_id + "/service.sh </dev/null >/dev/null 2>&1 &'";
}

std::string ModulePropCommand(const std::string &module_id, bool pending) {
  return std::string("su -c 'cat /data/adb/") + (pending ? "modules_update/" : "modules/") + module_id +
         "/module.prop'";
}

std::string PidofCommand() { return "su -c 'pidof lhsyncd'"; }

std::string ModulePropVersion(const std::string &text) {
  for (const std::string &l : Split(text, '\n')) {
    std::string t = Trim(l);
    if (!StartsWith(t, "version=")) continue;
    std::string v = Trim(t.substr(8));
    if (!v.empty() && (v[0] == 'v' || v[0] == 'V')) v = v.substr(1);
    return v;
  }
  return std::string();
}

bool CheckRoot(const Adb &adb, const std::string &serial) {
  platform::RunResult r = adb.Shell(serial, RootCheckCommand());
  return r.started && RootGranted(r.output);
}

std::string InstalledVersion(const Adb &adb, const std::string &serial, const std::string &module_id,
                             const std::vector<std::string> &replaces) {
  std::vector<std::string> cmds;
  if (!module_id.empty()) {
    cmds.push_back(ModulePropCommand(module_id, true));
    cmds.push_back(ModulePropCommand(module_id, false));
  }
  for (auto &id : replaces) cmds.push_back(ModulePropCommand(id, false));
  for (const std::string &cmd : cmds) {
    platform::RunResult r = adb.Shell(serial, cmd);
    if (r.exit_code != 0) continue;
    std::string v = ModulePropVersion(r.output);
    if (!v.empty()) return v;
  }
  return std::string();
}

InstallResult InstallModule(const Adb &adb, const std::string &serial, const std::string &file, double timeout_s) {
  InstallResult res;
  platform::RunResult push = adb.Run({"-s", serial, "push", file, kPushPath}, timeout_s);
  if (!push.started || push.exit_code != 0) {
    res.output = push.started ? LastLine(push.output) : push.error;
    res.exit_code = push.exit_code;
    return res;
  }
  platform::RunResult inst = adb.Shell(serial, InstallCommand(kPushPath), timeout_s);
  adb.Shell(serial, RemoveCommand(kPushPath));
  if (!inst.started || inst.exit_code != 0) {
    res.output = inst.started ? LastLine(inst.output) : inst.error;
    res.exit_code = inst.exit_code;
    return res;
  }
  res.ok = true;
  return res;
}

bool StartModule(const Adb &adb, const std::string &serial, const std::string &module_id) {
  platform::RunResult r = adb.Shell(serial, StartCommand(module_id), 30);
  return r.started && !r.timed_out;
}

bool DaemonRunning(const Adb &adb, const std::string &serial) {
  platform::RunResult r = adb.Shell(serial, PidofCommand());
  return r.exit_code == 0 && !Trim(r.output).empty();
}

}  // namespace setup
}  // namespace lhsync
