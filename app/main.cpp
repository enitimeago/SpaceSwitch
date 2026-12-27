// LHSync app.
#include <windows.h>

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>

#include "app/args.h"
#include "app/fixture_host.h"
#include "app/ico.h"
#include "app/overlay.h"
#include "app/pages/model.h"
#include "app/pages/page_app.h"
#include "app/preview.h"
#include "app/service_host.h"
#include "app/setup/payload.h"
#include "app/tray.h"
#include "app/window.h"
#include "core/util/version.h"
#include "platform/clock.h"
#include "platform/paths.h"
#include "platform/process.h"
#include "platform/single_instance.h"

using namespace lhsync;

namespace {

constexpr UINT kMsgShow = WM_APP + 2;     // a second start asks for the window
constexpr UINT_PTR kExitTimer = 2;

// State shared with the single-instance thread.
std::atomic<HWND> g_hwnd{nullptr};
std::atomic<bool> g_show_pending{false};

// Window rules of every window mode: tray icon, single-instance "show", --exit-after-ms, and in server mode the hidden
// start, hide on close and the end with the server process.
struct WindowRules {
  AppHost *host = nullptr;
  ServiceHost *service = nullptr;  // null for --fixture
  bool server = false;
  platform::Pid server_pid = 0;
  int exit_after_ms = 0;
  AppTray tray;
  overlay::Overlay dash;
  double last_alive_check = 0;

  WindowHooks Hooks(int initial_tab) {
    WindowHooks h;
    h.initial_tab = initial_tab;
    h.start_hidden = server;
    h.on_created = [this](void *native) {
      HWND hwnd = static_cast<HWND>(native);
      g_hwnd = hwnd;
      tray.Add(native, pages::StateOf(host->Model()).title);
      if (exit_after_ms > 0) SetTimer(hwnd, kExitTimer, (UINT)exit_after_ms, nullptr);
      if (g_show_pending.exchange(false)) PostMessageW(hwnd, kMsgShow, 0, 0);
    };
    h.on_poll = [this](void *native) {
      tray.SetTooltip(pages::StateOf(host->Model()).title);
      if (!server) return;
      double now = platform::MonotonicSeconds();
      bool alive = true;
      if (now - last_alive_check >= 1.0) {
        last_alive_check = now;
        alive = platform::ProcessAlive(server_pid);
        if (!alive) {
          DestroyWindow(static_cast<HWND>(native));
          return;
        }
      }
      if (service) {
        const pages::PageModel &m = service->Model();
        dash.Tick(*service, m.status.received && m.host == "steamvr");
      }
    };
    h.on_message = [this](void *native, unsigned msg, uintptr_t wp, intptr_t lp) {
      HWND hwnd = static_cast<HWND>(native);
      if (tray.OnMessage(native, msg, wp, lp)) return true;
      if (msg == kMsgShow) {
        ShowAppWindow(native, true);
        return true;
      }
      if (msg == WM_TIMER && wp == kExitTimer) {
        KillTimer(hwnd, kExitTimer);
        DestroyWindow(hwnd);
        return true;
      }
      if (msg == WM_CLOSE && server) {
        ShowWindow(hwnd, SW_HIDE);
        return true;
      }
      return false;
    };
    return h;
  }

  int Run(int initial_tab) {
    int rc = RunWindow(*host, Hooks(initial_tab));
    dash.Shutdown();
    tray.Remove();
    g_hwnd = nullptr;
    return rc;
  }
};

ServiceHost::Options HostOptions() { return AppHostOptions(setup::FindPayloadRoot(platform::ExecutableDir())); }

}  // namespace

int main(int argc, char **argv) {
  AttachParentConsole();
  AppArgs a;
  if (!ParseAppArgs(argc, argv, true, a)) return AppUsage("LHSync", true);

  if (a.mode == "version") {
    std::printf("%s\n", LHSYNC_VERSION);
    return 0;
  }
  if (a.mode == "preview") {
    int n = RenderPreview(a.value, LHSYNC_VERSION);
    return n > 0 ? 0 : 1;
  }
  if (a.mode == "write-icon") {
    std::string error;
    if (!WriteAppIconFile(a.value, &error)) {
      std::fprintf(stderr, "write-icon: %s\n", error.c_str());
      return 1;
    }
    return 0;
  }

  // One instance per user: a second start shows the first instance's window and ends.
  platform::SingleInstance instance;
  std::string instance_error;
  bool first = instance.Acquire(
      platform::AppInstanceName(),
      [] {
        HWND h = g_hwnd.load();
        if (h)
          PostMessageW(h, kMsgShow, 0, 0);
        else
          g_show_pending = true;
      },
      &instance_error);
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
    host.on_first_status = [](const pages::PageModel &m) {
      if (m.Setting("show_window_on_start", true)) ShowAppWindow(g_hwnd.load(), false);
    };
  host.Start();
  int rc = rules.Run(a.mode == "modules" ? pages::kTabModules : pages::kTabStatus);
  host.Stop();
  return rc;
}
