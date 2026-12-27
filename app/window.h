// The desktop window and the seams around it.
#pragma once
#include <cstdint>
#include <functional>
#include <string>

#include "app/pages/command.h"
#include "app/pages/model.h"

namespace lhsync {

class AppHost {
 public:
  virtual ~AppHost() = default;
  virtual pages::PageModel &Model() = 0;
  // Every command the pages trigger: service, app and setup commands.
  virtual void OnCommand(const pages::Command &c) = 0;
  // Called every 33 ms on the UI thread. true when the model changed.
  virtual bool Poll() { return false; }
  // Called before each Poll with the window's open tab and whether the window is shown (visible, not minimised).
  virtual void ShowingTab(int tab, bool visible) {
    (void)tab;
    (void)visible;
  }
};

struct WindowHooks {
  int initial_tab = 0;
  // The window is created hidden; ShowAppWindow shows it.
  bool start_hidden = false;
  // Called on the UI thread every 33 ms after AppHost::Poll.
  std::function<void(void *native)> on_poll;
  // Called once with the native window handle (HWND on Windows) after the window exists.
  std::function<void(void *native)> on_created;
  // Called on the UI thread for a native message the window does not handle (tray icon callbacks, the single-instance
  // "show" message).
  std::function<bool(void *native, unsigned msg, uintptr_t wparam, intptr_t lparam)> on_message;
};

// Opens the window (914 x 571 effective pixels, DPI aware) and runs its message loop. Returns the exit code.
int RunWindow(AppHost &host, const WindowHooks &hooks);

// Opens a web address or a folder with the system's handler. path is UTF-8.
bool OpenExternal(const std::string &path);

// Shows the window, restores it from minimised and brings it to the front (activate false: without the focus).
void ShowAppWindow(void *native, bool activate);

// Attaches standard output and error to the console of the parent process, when there is one.
void AttachParentConsole();

}  // namespace lhsync
