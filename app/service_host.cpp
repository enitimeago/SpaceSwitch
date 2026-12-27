#include "app/service_host.h"

#include <utility>

#include "app/host_facts.h"
#include "app/pages/page_app.h"
#include "core/util/files.h"
#include "core/util/strings.h"
#include "platform/clock.h"
#include "platform/paths.h"
#include "platform/process.h"

namespace lhsync {

using pages::Command;

ServiceHost::ServiceHost(Options options) : opt_(std::move(options)) {
  model_.app_version = opt_.app_version;
  ControlClient::Options co;
  co.endpoint = opt_.endpoint;
  control_ = std::make_unique<ControlClient>(co);
  setup_ = std::make_unique<setup::SetupRunner>(opt_.setup);
  model_.setup.adb_found = !opt_.setup.adb_exe.empty();
}

ServiceHost::~ServiceHost() { Stop(); }

void ServiceHost::Start() {
  control_->Start();
  setup_->Start();
}

void ServiceHost::Stop() {
  control_->Stop();
  setup_->Stop();
  if (update_thread_.joinable()) update_thread_.join();
}

bool ServiceHost::Open(const std::string &path) const {
  if (path.empty()) return false;
  return opt_.open ? opt_.open(path) : platform::OpenWithSystem(path);
}

namespace {

// A file of the data folder; the separator follows the folder text: '\' for a Windows path, else '/'.
std::string DataFile(const std::string &dir, const char *name) {
  bool win = dir.find('\\') != std::string::npos;
  char e = dir.back();
  return dir + ((e == '\\' || e == '/') ? "" : (win ? "\\" : "/")) + name;
}

}  // namespace

void ServiceHost::OnCommand(const Command &c) {
  if (pages::IsServiceCommand(c)) {
    control_->Send(c);
    return;
  }
  switch (c.kind) {
    case Command::OpenDataFolder:
      Open(model_.data_dir);
      break;
    case Command::OpenLog:
      if (!model_.data_dir.empty()) Open(DataFile(model_.data_dir, "lhsync.log"));
      break;
    case Command::OpenDownloadPage:
      Open(ReleasePageUrl(opt_.repository));
      break;
    case Command::OpenModulesFolder:
      // The folder is made when it is absent: the file manager opens an existing folder.
      if (!opt_.setup.modules_dir.empty() && platform::CreateDirs(opt_.setup.modules_dir)) Open(opt_.setup.modules_dir);
      break;
    case Command::SetupSshInstall: {
      // With the controller relay on, the install takes this PC's relay key file to the headset.
      Command s = c;
      s.value.clear();
      if (model_.Setting("controller_relay", false) && !model_.data_dir.empty()) {
        std::string file = DataFile(model_.data_dir, "relay.key");
        if (FileExists(file)) s.value = file;
      }
      setup_->OnCommand(s);
      break;
    }
    case Command::SetupInstall:
    case Command::SetupChooseDevice:
    case Command::SetupAdbRestart:
      setup_->OnCommand(c);
      break;
#ifdef __linux__
    case Command::SetupPcInstall:
    case Command::SetupPcUninstall:
    case Command::SetupMonado:
      setup_->OnCommand(c);
      break;
#endif
    default:
      // Windows: SetupPcInstall, SetupPcUninstall, SetupMonado; the rows for this computer are absent there.
      break;
  }
}

void ServiceHost::ShowingTab(int tab, bool visible) {
  window_tab_ = tab;
  window_visible_ = visible;
  UpdateSetupActive();
}

void ServiceHost::OverlayShowingTab(int tab, bool visible) {
  overlay_tab_ = tab;
  overlay_visible_ = visible;
  UpdateSetupActive();
}

void ServiceHost::UpdateSetupActive() {
  setup_->SetActive((window_visible_ && window_tab_ == pages::kTabModules) ||
                    (overlay_visible_ && overlay_tab_ == pages::kTabModules));
}

void ServiceHost::StartUpdateCheck() {
  std::string base = opt_.api_base, repo = opt_.repository, version = opt_.app_version;
  update_thread_ = std::thread([this, base, repo, version] {
    UpdateResult r = CheckForUpdate(base, repo, version);
    std::lock_guard<std::mutex> lock(update_mu_);
    update_ = r;
    update_done_ = true;
  });
}

bool ServiceHost::Poll() {
  bool changed = control_->Poll(model_);
  changed |= setup_->Poll(model_.setup);
#ifdef __linux__
  bool rows = setup_->pc_rows_shown();
  if (rows != model_.linux_rows) {
    model_.linux_rows = rows;
    changed = true;
  }
#endif
  // While no service answers, the reason is read every 2 s.
  if (model_.Live()) {
    if (!model_.no_service.empty()) {
      model_.no_service.clear();
      changed = true;
    }
    next_host_facts_ = 0;
  } else if (platform::MonotonicSeconds() >= next_host_facts_) {
    next_host_facts_ = platform::MonotonicSeconds() + 2.0;
    std::string reason = opt_.no_service_reason ? opt_.no_service_reason() : NoServiceReason();
    if (reason != model_.no_service) {
      model_.no_service = reason;
      changed = true;
    }
  }
  if (!first_status_ && model_.status.received) {
    first_status_ = true;
    if (model_.Setting("check_updates", true)) StartUpdateCheck();
    if (on_first_status) on_first_status(model_);
  }
  {
    std::lock_guard<std::mutex> lock(update_mu_);
    if (update_done_) {
      update_done_ = false;
      if (update_.ok && update_.newer && model_.update_version != update_.version) {
        model_.update_version = update_.version;
        changed = true;
      }
    }
  }
  return changed;
}

}  // namespace lhsync
