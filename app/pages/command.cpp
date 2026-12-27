#include "app/pages/command.h"

#include "core/util/json.h"
#include "core/util/strings.h"

namespace lhsync {
namespace pages {

namespace {

struct Name {
  Command::Kind kind;
  const char *name;
};

const Name kNames[] = {
    {Command::Pause, "pause"},
    {Command::Realign, "realign"},
    {Command::ResetRoom, "reset_room"},
    {Command::Record, "record"},
    {Command::SaveReport, "save_report"},
    {Command::Set, "set"},
    {Command::ChooseHeadset, "choose_headset"},
    {Command::UpdateHeadset, "update_headset"},
    {Command::OpenDataFolder, "open_data_folder"},
    {Command::OpenLog, "open_log"},
    {Command::OpenDownloadPage, "open_download_page"},
    {Command::OpenModulesFolder, "open_modules_folder"},
    {Command::SetupInstall, "setup_install"},
    {Command::SetupChooseDevice, "setup_choose_device"},
    {Command::SetupSshInstall, "setup_ssh_install"},
    {Command::SetupPcInstall, "setup_pc_install"},
    {Command::SetupPcUninstall, "setup_pc_uninstall"},
    {Command::SetupMonado, "setup_monado"},
    {Command::SetupAdbRestart, "setup_adb_restart"},
};

const char *NameOf(Command::Kind k) {
  for (auto &n : kNames)
    if (n.kind == k) return n.name;
  return "";
}

}  // namespace

bool IsServiceCommand(const Command &c) { return c.kind <= Command::UpdateHeadset; }

std::string ServiceCommandJson(const Command &c, int id) {
  if (!IsServiceCommand(c)) return std::string();
  JsonWriter w;
  w.BeginObject().Key("type").Str("command").Key("id").Int(id).Key("cmd").Str(NameOf(c.kind));
  switch (c.kind) {
    case Command::Pause:
    case Command::Record:
      w.Key("on").Bool(c.on);
      break;
    case Command::Set: {
      w.Key("key").Str(c.key).Key("value");
      JVal v;
      if (JParse(c.value, v))
        w.Value(v);
      else
        w.Str(c.value);
      break;
    }
    case Command::ChooseHeadset:
      w.Key("headset").Str(c.id);
      break;
    default:
      break;
  }
  w.EndObject();
  return w.str();
}

bool CommandFromAction(const std::string &action, Command &out) {
  if (!StartsWith(action, "cmd:")) return false;
  std::string rest = action.substr(4);
  size_t p = rest.find(':');
  std::string name = rest.substr(0, p);
  std::string arg = p == std::string::npos ? std::string() : rest.substr(p + 1);
  for (auto &n : kNames) {
    if (name != n.name) continue;
    Command c;
    c.kind = n.kind;
    switch (n.kind) {
      case Command::Pause:
      case Command::Record:
      case Command::SetupMonado:
      case Command::SetupAdbRestart:
        c.on = arg == "1";
        break;
      case Command::Set: {
        size_t q = arg.find(':');
        if (q == std::string::npos) return false;
        c.key = arg.substr(0, q);
        c.value = arg.substr(q + 1);
        break;
      }
      case Command::ChooseHeadset:
      case Command::SetupChooseDevice:
      case Command::SetupSshInstall:
        c.id = arg;
        break;
      case Command::SetupInstall:
        c.arg = arg;
        break;
      default:
        break;
    }
    out = c;
    return true;
  }
  return false;
}

std::string ActionOf(const Command &c) {
  std::string a = std::string("cmd:") + NameOf(c.kind);
  switch (c.kind) {
    case Command::Pause:
    case Command::Record:
    case Command::SetupMonado:
    case Command::SetupAdbRestart:
      return a + (c.on ? ":1" : ":0");
    case Command::Set:
      return a + ":" + c.key + ":" + c.value;
    case Command::ChooseHeadset:
    case Command::SetupChooseDevice:
    case Command::SetupSshInstall:
      return a + ":" + c.id;
    case Command::SetupInstall:
      return a + ":" + c.arg;
    default:
      return a;
  }
}

}  // namespace pages
}  // namespace lhsync
