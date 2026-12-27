// The Setup tab's rows for this computer (Linux): the SteamVR driver and the Monado host.
#pragma once
#include <functional>
#include <string>
#include <vector>

#include "app/setup/adb.h"
#include "platform/driver_link.h"

namespace lhsync {
namespace setup {

struct PcInstallOptions {
  std::string data_dir;       // <data>
  std::string config_dir;     // <config>
  std::string payload_root;   // "" : no payload (Install and On fail)
  std::string vrpaths_file;   // openvrpaths.vrpath
  std::string steam_dir;      // Steam's folder; "": ~/.steam/root
  // OpenXR active runtime manifests in order; the first that exists is the active one.
  std::vector<std::string> openxr_runtime_files;
  // Command of vrpathreg; "" : <first "runtime" entry of openvrpaths.vrpath>/bin/vrpathreg.sh.
  std::string vrpathreg;
  double command_timeout_s = 30.0;
  RunFn run;                                          // empty: platform::RunProcess
  std::function<bool(const std::string &exe)> start;  // empty: platform::StartDetached
  std::function<int(const std::string &name)> stop;   // processes of this user named name ended; empty: StopByName
};

// Options from the environment: $XDG_DATA_HOME, $XDG_CONFIG_HOME, $HOME, $XDG_CONFIG_DIRS (default /etc/xdg).
PcInstallOptions PcInstallOptionsFromEnv(const std::string &payload_root);

struct PcFacts {
  bool steamvr = false;           // openvrpaths.vrpath exists
  bool monado_runtime = false;    // the active OpenXR runtime is Monado or WiVRn
  bool driver_installed = false;
  bool monado_enabled = false;
  bool monado_pending = false;    // enabled, and this login has no STEAMVR_PATH for it yet (it comes with the next)
  std::string update;             // version of the payload when the installed files are older; "" otherwise
};

class PcInstall {
 public:
  explicit PcInstall(PcInstallOptions options);

  PcFacts Read() const;
  // false: *error holds the reason (the last output line of a failed command).
  bool InstallDriver(std::string *error);
  bool UninstallDriver(std::string *error);
  bool SetMonado(bool on, std::string *error);

  // Paths the operations use.
  std::string AppDir() const;          // <data>/LHSync/app
  std::string DriverDir() const;       // <data>/LHSync/app/lhsync
  std::string DesktopFile() const;     // <data>/applications/lhsync.desktop
  std::string AutostartFile() const;   // <config>/autostart/lhsync-monado.desktop
  std::string MonadoExe() const;       // <data>/LHSync/app/lhsync-monado
  std::string VrPathReg() const;       // "" when unknown

  const PcInstallOptions &options() const { return opt_; }

 private:
  bool CopyPayload(std::string *error);
  platform::DriverLink Link() const;
  enum class Reg { Done, Missing, Refused };  // Missing: no vrpathreg to run; Refused: it ran and failed
  Reg RunVrPathReg(const char *verb, std::string *error);

  PcInstallOptions opt_;
};

// The text of lhsync.desktop and lhsync-monado.desktop for an installed app folder.
std::string AppDesktopEntry(const std::string &app_dir);
std::string MonadoDesktopEntry(const std::string &app_dir);

// true when "external_drivers" of an openvrpaths.vrpath text lists driver_dir (trailing '/' ignored).
bool VrPathsListsDriver(const std::string &json_text, const std::string &driver_dir);
// The text without driver_dir in "external_drivers"; "" when it isn't listed there.
std::string VrPathsWithoutDriver(const std::string &json_text, const std::string &driver_dir);
// The first "runtime" entry of an openvrpaths.vrpath text; "" when absent.
std::string VrPathsRuntime(const std::string &json_text);
// true when an OpenXR runtime manifest text names Monado or WiVRn (runtime.name or runtime.library_path, any case), or
// names a libmonado (runtime.MND_libmonado_path).
bool IsMonadoRuntimeManifest(const std::string &json_text, const std::string &path);

// Sends SIGTERM to every process of this user whose /proc/<pid>/comm is name. Returns the number signalled.
int StopByName(const std::string &name);

}  // namespace setup
}  // namespace lhsync
