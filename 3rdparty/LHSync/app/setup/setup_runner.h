// Headset setup worker (Modules tab).
#pragma once
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "app/pages/command.h"
#include "app/pages/model.h"
#include "app/setup/adb.h"
#include "app/setup/root_module.h"
#include "app/setup/ssh.h"
#ifdef __linux__
#include "app/setup/pc_install_linux.h"
#endif

namespace lhsync {
namespace setup {

class SetupRunner {
 public:
  using ConsoleFn = std::function<bool(const std::string &parts_dir, const std::string &file,
                                       const std::string &script, const std::string &target, const SshRelayKey &key,
                                       std::string *error)>;
  struct Options {
    std::string adb_exe;               // "" : adb_found false
    std::vector<Module> builtin;       // the built-in modules, each with dir set to the folder of its install.file
    std::string modules_dir;           // the modules folder; "" : none
    uint16_t adb_server_port = 5037;
    uint16_t discovery_port = 47281;
    double poll_s = 2.0;               // device poll
    double start_wait_s = 6.0;         // wait before pidof
    double probe_s = 20.0;             // discovery query
    double ssh_before_s = 1.0;         // discovery query before the console opens: does this version run already
    double ssh_probe_s = 180.0;        // discovery query after the console opened
    double command_timeout_s = 30.0;
    double install_timeout_s = 180.0;  // push and install
    std::function<std::vector<uint32_t>()> probe_targets;  // empty: BroadcastTargets()
    RunFn run;                         // empty: platform::RunProcess
    ConsoleFn start_console;           // empty: StartSshConsole
#ifdef __linux__
    bool pc_rows = false;              // the rows for this computer
    PcInstallOptions pc;
#endif
  };

  explicit SetupRunner(Options options);
  ~SetupRunner();  // Stop()
  SetupRunner(const SetupRunner &) = delete;
  SetupRunner &operator=(const SetupRunner &) = delete;

  void Start();
  // Joins the worker; runs "adb kill-server" when this runner started the adb server.
  void Stop();

  // true while the Modules tab is shown. A change from false to true asks the adb question again after a refusal.
  void SetActive(bool shown);
  // SetupInstall, SetupChooseDevice, SetupSshInstall, SetupAdbRestart; with pc_rows SetupPcInstall, SetupPcUninstall,
  // SetupMonado.
  void OnCommand(const pages::Command &c);

  // Copies the setup facts into m when they changed since the last call. true when m changed.
  bool Poll(pages::SetupModel &m);
  pages::SetupModel Snapshot() const;
  // Number of finished worker rounds (tests wait on it).
  uint64_t rounds() const;
  bool started_server() const;
  // true when the rows for this computer are shown: pc_rows and openvrpaths.vrpath exists or the active OpenXR runtime
  // is Monado or WiVRn.
  bool pc_rows_shown() const;
  // Reason of the last failed PC install command; empty after a success.
  std::string pc_error() const;

 private:
  void Run();
  void Changed();  // with mu_ held
  // Reads the modules folder; a changed list goes into the model. Worker thread (and the constructor).
  void LoadModules();
  bool WaitFor(double seconds);  // false when stopping
  void CheckServer(const Adb &adb);
  void PollSteps(const Adb &adb);
  // "adb connect" to each device that announces adb over TCP (mDNS service _adb._tcp).
  void ConnectAnnounced(const Adb &adb);
  void Install(const Adb &adb);
  // key_file: path of this PC's relay key file, or empty; it goes to a module whose manifest names the option.
  void SshInstall(const std::string &manifest_id, const std::string &target, const std::string &key_file);
  void PcRound(const pages::Command *cmd);
  std::vector<uint32_t> Targets() const;
  // The adb_root_module module whose codenames hold a prefix of `codename`; nullptr when none does.
  const Module *ModuleFor(const std::string &codename, std::string *model) const;

  Options opt_;
  std::thread thread_;
  mutable std::mutex mu_;
  std::condition_variable cv_;
  bool stop_ = false;
  bool active_ = false;
  bool woken_ = false;
  std::deque<pages::Command> commands_;

  pages::SetupModel model_;
  uint64_t rev_ = 1, polled_rev_ = 0, rounds_ = 0;

  // Worker state.
  std::vector<Module> modules_;  // the list the steps use
  bool server_checked_ = false;
  bool started_server_ = false;
  int answer_ = -1;  // SetupAdbRestart: -1 none, 0 no, 1 yes
  std::map<std::string, std::string> codenames_;  // serial -> ro.product.device
  bool pc_shown_ = false;
  std::string pc_error_;
};

}  // namespace setup
}  // namespace lhsync
