// Host of the app: the control client, the headset setup runner, the app commands and the update check.
#pragma once
#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

#include "app/control_client.h"
#include "app/setup/setup_runner.h"
#include "app/update_check.h"
#include "app/window.h"

namespace lhsync {

class ServiceHost : public AppHost {
 public:
  struct Options {
    std::string app_version;
    std::string endpoint;             // control endpoint name
    setup::SetupRunner::Options setup;
    std::string api_base = kGitHubApi;
    std::string repository = LHSYNC_REPOSITORY;
    std::function<bool(const std::string &)> open;  // empty: platform::OpenWithSystem
    std::function<std::string()> no_service_reason;  // empty: NoServiceReason (app/host_facts.h)
  };

  explicit ServiceHost(Options options);
  ~ServiceHost() override;  // Stop()

  void Start();
  void Stop();

  pages::PageModel &Model() override { return model_; }
  void OnCommand(const pages::Command &c) override;
  bool Poll() override;
  void ShowingTab(int tab, bool visible) override;
  // The dashboard overlay's open tab and whether the overlay is visible.
  void OverlayShowingTab(int tab, bool visible);

  // Called once from Poll when the first status message arrived.
  std::function<void(const pages::PageModel &)> on_first_status;

  ControlClient *control() { return control_.get(); }
  setup::SetupRunner &setup() { return *setup_; }

 private:
  void UpdateSetupActive();
  void StartUpdateCheck();
  bool Open(const std::string &path) const;

  Options opt_;
  pages::PageModel model_;
  std::unique_ptr<ControlClient> control_;
  std::unique_ptr<setup::SetupRunner> setup_;
  bool first_status_ = false;
  double next_host_facts_ = 0;  // s, time of the next no-service check
  int window_tab_ = 0, overlay_tab_ = 0;
  bool window_visible_ = false, overlay_visible_ = false;

  std::thread update_thread_;
  std::mutex update_mu_;
  bool update_done_ = false;
  UpdateResult update_;
};

}  // namespace lhsync
