// Commands the user triggers on the pages.
#pragma once
#include <string>

namespace lhsync {
namespace pages {

struct Command {
  enum Kind {
    // Service.
    Pause,          // on
    Realign,
    ResetRoom,
    Record,         // on
    SaveReport,
    Set,            // key, value (JSON text)
    ChooseHeadset,  // id: headset id or "auto"
    UpdateHeadset,  // the connected headset part updates itself to the latest release
    // App.
    OpenDataFolder,
    OpenLog,
    OpenDownloadPage,
    OpenModulesFolder,
    // Setup.
    SetupInstall,       // arg: "install", "update" or "reinstall"
    SetupChooseDevice,  // id: adb serial
    SetupSshInstall,    // id: module id; arg: user@address; value: path of this PC's relay key file or empty (the
                        // app sets it)
    SetupPcInstall,
    SetupPcUninstall,
    SetupMonado,        // on
    SetupAdbRestart,    // on: restart the running adb server of another version; off: leave it
  };
  Kind kind = Realign;
  bool on = false;
  std::string key, value, id, arg;

  bool operator==(const Command &o) const {
    return kind == o.kind && on == o.on && key == o.key && value == o.value && id == o.id && arg == o.arg;
  }
};

bool IsServiceCommand(const Command &c);

// The control protocol line of a service command, without the newline:
// {"type":"command","id":N,"cmd":"set","key":"enabled","value":false}.
std::string ServiceCommandJson(const Command &c, int id);

// Command of a page action "cmd:<name>[:<arg>...]". false for other actions.
bool CommandFromAction(const std::string &action, Command &out);

// Page action text of a command (the inverse of CommandFromAction).
std::string ActionOf(const Command &c);

}  // namespace pages
}  // namespace lhsync
