// Tray icon (Windows notification area): the app icon, the state title as tooltip; a click shows the window.
#pragma once
#include <cstdint>
#include <memory>
#include <string>

namespace lhsync {

class AppTray {
 public:
  AppTray();
  ~AppTray();  // Remove()
  AppTray(const AppTray &) = delete;
  AppTray &operator=(const AppTray &) = delete;

  // Adds the icon for the window (HWND on Windows).
  bool Add(void *native_window, const std::string &tooltip);
  // Sets the tooltip; at most 127 UTF-16 units are shown.
  void SetTooltip(const std::string &tooltip);
  void Remove();
  // Handles the icon's callback message and the taskbar's re-creation. true when the message was the tray's.
  bool OnMessage(void *native_window, unsigned msg, uintptr_t wparam, intptr_t lparam);

  struct Impl;

 private:
  std::unique_ptr<Impl> impl_;
};

}  // namespace lhsync
