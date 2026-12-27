#include <windows.h>
#include <shellapi.h>

#include <memory>
#include <vector>

#include "app/tray.h"
#include "app/window.h"
#include "ui/icons.h"
#include "ui/offscreen.h"

namespace lhsync {

namespace {

constexpr UINT kTrayMsg = WM_APP + 1;
constexpr UINT kTrayId = 1;
constexpr int kIconResource = 1;

std::wstring Wide(const std::string &s) {
  if (s.empty()) return std::wstring();
  int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
  std::wstring w((size_t)n, L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &w[0], n);
  return w;
}

// The app icon at the small icon size: the icon resource, else drawn.
HICON SmallIcon() {
  int cx = GetSystemMetrics(SM_CXSMICON), cy = GetSystemMetrics(SM_CYSMICON);
  HICON icon = (HICON)LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(kIconResource), IMAGE_ICON, cx, cy, 0);
  if (icon) return icon;
  std::unique_ptr<ui::OffscreenTarget> t = ui::CreateOffscreenTarget(cx, cy, 1.0f);
  if (!t) return nullptr;
  ui::Canvas &cv = t->Begin();
  cv.Clear(ui::Rgb(0, 0));
  ui::DrawAppIcon(cv, 0, 0, (float)cx);
  std::vector<uint8_t> bgra;
  if (!t->End() || !t->Pixels(bgra)) return nullptr;
  std::vector<uint8_t> mask((size_t)((cx + 15) / 16 * 2) * cy, 0);
  ICONINFO ii = {};
  ii.fIcon = TRUE;
  ii.hbmMask = CreateBitmap(cx, cy, 1, 1, mask.data());
  ii.hbmColor = CreateBitmap(cx, cy, 1, 32, bgra.data());
  icon = CreateIconIndirect(&ii);
  DeleteObject(ii.hbmMask);
  DeleteObject(ii.hbmColor);
  return icon;
}

}  // namespace

struct AppTray::Impl {
  HWND hwnd = nullptr;
  HICON icon = nullptr;
  bool added = false;
  std::wstring tip;
  UINT taskbar_created = RegisterWindowMessageW(L"TaskbarCreated");

  void Fill(NOTIFYICONDATAW &nid) const {
    nid = {};
    nid.cbSize = sizeof nid;
    nid.hWnd = hwnd;
    nid.uID = kTrayId;
    nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP | NIF_SHOWTIP;
    nid.uCallbackMessage = kTrayMsg;
    nid.hIcon = icon;
    wcsncpy_s(nid.szTip, tip.c_str(), _TRUNCATE);
  }

  bool AddIcon() {
    NOTIFYICONDATAW nid;
    Fill(nid);
    added = Shell_NotifyIconW(NIM_ADD, &nid) != FALSE;
    if (added) {
      nid.uVersion = NOTIFYICON_VERSION_4;
      Shell_NotifyIconW(NIM_SETVERSION, &nid);
    }
    return added;
  }
};

AppTray::AppTray() : impl_(std::make_unique<Impl>()) {}
AppTray::~AppTray() { Remove(); }

bool AppTray::Add(void *native_window, const std::string &tooltip) {
  Impl &d = *impl_;
  d.hwnd = static_cast<HWND>(native_window);
  d.tip = Wide(tooltip);
  if (!d.icon) d.icon = SmallIcon();
  return d.AddIcon();
}

void AppTray::SetTooltip(const std::string &tooltip) {
  Impl &d = *impl_;
  std::wstring w = Wide(tooltip);
  if (w == d.tip) return;
  d.tip = w;
  if (!d.added) return;
  NOTIFYICONDATAW nid;
  d.Fill(nid);
  Shell_NotifyIconW(NIM_MODIFY, &nid);
}

void AppTray::Remove() {
  Impl &d = *impl_;
  if (d.added) {
    NOTIFYICONDATAW nid;
    d.Fill(nid);
    Shell_NotifyIconW(NIM_DELETE, &nid);
    d.added = false;
  }
  if (d.icon) DestroyIcon(d.icon);
  d.icon = nullptr;
}

bool AppTray::OnMessage(void *native_window, unsigned msg, uintptr_t, intptr_t lparam) {
  Impl &d = *impl_;
  if (msg == d.taskbar_created && d.hwnd) {
    d.AddIcon();
    return true;
  }
  if (msg != kTrayMsg) return false;
  // NOTIFYICON_VERSION_4: the event is the low word of lparam.
  UINT event = LOWORD(lparam);
  if (event == WM_LBUTTONUP || event == NIN_SELECT || event == NIN_KEYSELECT || event == WM_LBUTTONDBLCLK)
    ShowAppWindow(native_window, true);
  return true;
}

}  // namespace lhsync
