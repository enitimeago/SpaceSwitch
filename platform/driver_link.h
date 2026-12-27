// LHSync in front of the base station driver under Monado and WiVRn. They load it from SteamVR's folder, or from
// $STEAMVR_PATH in its place: <data>/LHSync/steamvr, where everything is a link to SteamVR's except that driver. SteamVR's
// own folder stays as it is. The variable is set by <config>/environment.d/60-lhsync.conf, from the next login on.
#pragma once
#include <string>

namespace lhsync {
namespace platform {

struct DriverLink {
  std::string steam;       // Steam's folder; "": ~/.steam/root
  std::string data_dir;    // ~/.local/share
  std::string config_dir;  // ~/.config
  std::string shim;        // LHSync's driver_lighthouse.so

  std::string Folder() const { return data_dir + "/LHSync/steamvr"; }
  // Makes the folder and the setting, again when they're there: SteamVR may have moved or changed.
  bool Enable(std::string *error) const;
  // Takes the setting away. The folder stays, with links alone: programs of this login still use it.
  bool Disable(std::string *error) const;
  // true: programs started from now on in this environment get LHSync's.
  bool Active() const;
};

}  // namespace platform
}  // namespace lhsync
