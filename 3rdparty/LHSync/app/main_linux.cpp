// LHSync app (Linux), executable lhsync.
#include <SDL2/SDL.h>

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <string>
#include <system_error>

#include "app/args.h"
#include "app/fixture_host.h"
#include "app/overlay.h"
#include "app/pages/model.h"
#include "app/pages/page_app.h"
#include "app/preview.h"
#include "app/service_host.h"
#include "app/setup/payload.h"
#include "app/setup/pc_install_linux.h"
#include "app/window.h"
#include "core/util/version.h"
#include "platform/clock.h"
#include "platform/paths.h"
#include "platform/process.h"
#include "platform/single_instance.h"

using namespace lhsync;

namespace {

constexpr unsigned kMsgClose = 0x0010;  // app/window_sdl.cpp: the close button

// A second start asks for the window; the single-instance thread sets the flag, on_poll shows the window.
std::atomic<bool> g_show_pending{false};

void PushQuit() {
  SDL_Event q;
  q.type = SDL_QUIT;
  SDL_PushEvent(&q);
}

// Window rules of every window mode: single-instance "show", --exit-after-ms, and in server mode the hidden start, hide
// on close, the dashboard overlay and the end with the server process.
struct WindowRules {
  AppHost *host = nullptr;
  ServiceHost *service = nullptr;  // null for --fixture
  bool server = false;
  platform::Pid server_pid = 0;
  int exit_after_ms = 0;
  overlay::Overlay dash;
  double start = 0;
  double last_alive_check = 0;
  void *window = nullptr;
  bool show_on_first_status = false;

  WindowHooks Hooks(int initial_tab) {
    WindowHooks h;
    h.initial_tab = initial_tab;
    h.start_hidden = server;
    h.on_created = [this](void *native) { window = native; };
    h.on_poll = [this](void *native) {
      double now = platform::MonotonicSeconds();
      if (g_show_pending.exchange(false)) ShowAppWindow(native, true);
      if (show_on_first_status) {
        show_on_first_status = false;
        ShowAppWindow(native, false);
      }
      if (exit_after_ms > 0 && (now - start) * 1000.0 >= exit_after_ms) {
        exit_after_ms = 0;
        PushQuit();
        return;
      }
      if (!server) return;
      if (now - last_alive_check >= 1.0) {
        last_alive_check = now;
        if (!platform::ProcessAlive(server_pid)) {
          PushQuit();
          return;
        }
      }
      if (service) {
        const pages::PageModel &m = service->Model();
        dash.Tick(*service, m.status.received && m.host == "steamvr");
      }
    };
    h.on_message = [this](void *native, unsigned msg, uintptr_t, intptr_t) {
      if (msg == kMsgClose && server) {
        SDL_HideWindow(static_cast<SDL_Window *>(native));
        return true;
      }
      return false;
    };
    return h;
  }

  int Run(int initial_tab) {
    start = platform::MonotonicSeconds();
    int rc = RunWindow(*host, Hooks(initial_tab));
    dash.Shutdown();
    window = nullptr;
    return rc;
  }
};

// Sets LHSYNC_FONT_DIR, the canvas's first font folder, to <payload root>/fonts unless it names an existing folder. The
// folder it names can be gone: lhsync-monado passes on the variable of the AppImage that started it.
void UsePayloadFonts() {
  std::error_code ec;
  const char *env = std::getenv("LHSYNC_FONT_DIR");
  if (env && std::filesystem::is_directory(env, ec)) return;
  std::string root = setup::FindPayloadRoot(platform::ExecutableDir());
  if (root.empty()) return;
  std::filesystem::path fonts = std::filesystem::path(root) / "fonts";
  if (std::filesystem::is_directory(fonts, ec)) setenv("LHSYNC_FONT_DIR", fonts.string().c_str(), 1);
}

ServiceHost::Options HostOptions() {
  std::string root = setup::FindPayloadRoot(platform::ExecutableDir());
  ServiceHost::Options o = AppHostOptions(root);
  o.setup.pc_rows = true;
  o.setup.pc = setup::PcInstallOptionsFromEnv(root);
  return o;
}

}  // namespace

int main(int argc, char **argv) {
  AttachParentConsole();
  AppArgs a;
  if (!ParseAppArgs(argc, argv, false, a)) return AppUsage("lhsync", false);
  UsePayloadFonts();

  if (a.mode == "version") {
    std::printf("%s\n", LHSYNC_VERSION);
    return 0;
  }
  if (a.mode == "preview") {
    int n = RenderPreview(a.value, LHSYNC_VERSION);
    return n > 0 ? 0 : 1;
  }

  // One instance per user: a second start shows the first instance's window and ends.
  platform::SingleInstance instance;
  std::string instance_error;
  bool first = instance.Acquire(platform::AppInstanceName(), [] { g_show_pending = true; }, &instance_error);
  if (!first) {
    if (!instance_error.empty()) std::fprintf(stderr, "single instance: %s\n", instance_error.c_str());
    return 0;
  }

  WindowRules rules;
  rules.exit_after_ms = a.exit_after_ms;

  if (a.mode == "fixture") {
    pages::PageModel model;
    if (!LoadFixtureFile(a.value, model)) return 1;
    FixtureHost host(model);
    rules.host = &host;
    return rules.Run(pages::kTabStatus);
  }

  ServiceHost host(HostOptions());
  rules.host = &host;
  rules.service = &host;
  rules.server = a.mode == "server";
  rules.server_pid = a.server_pid;
  if (rules.server)
    host.on_first_status = [&rules](const pages::PageModel &m) {
      if (m.Setting("show_window_on_start", true)) rules.show_on_first_status = true;
    };
  host.Start();
  int rc = rules.Run(a.mode == "modules" ? pages::kTabModules : pages::kTabStatus);
  host.Stop();
  return rc;
}
