// Desktop window (Windows): Win32 window, Direct2D drawing, mouse, wheel, keyboard and clipboard input.
#include <windows.h>
#include <shellapi.h>
#include <windowsx.h>

#include <chrono>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

#include "app/pages/page_app.h"
#include "app/pages/strings.h"
#include "app/window.h"
#include "ui/canvas_d2d.h"
#include "ui/icons.h"
#include "ui/offscreen.h"
#include "ui/theme.h"

namespace lhsync {

namespace {

constexpr UINT_PTR kTimerId = 1;
constexpr UINT kTimerMs = 33;
const wchar_t kClassName[] = L"LHSyncWindow";

std::wstring Wide(const std::string &s) {
  if (s.empty()) return std::wstring();
  int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
  std::wstring w((size_t)n, L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &w[0], n);
  return w;
}

std::string Utf8(const wchar_t *w, int n) {
  if (n <= 0) return std::string();
  int m = WideCharToMultiByte(CP_UTF8, 0, w, n, nullptr, 0, nullptr, nullptr);
  std::string s((size_t)m, '\0');
  WideCharToMultiByte(CP_UTF8, 0, w, n, &s[0], m, nullptr, nullptr);
  return s;
}

// The application icon drawn at size x size pixels.
HICON MakeIcon(int size) {
  std::unique_ptr<ui::OffscreenTarget> t = ui::CreateOffscreenTarget(size, size, 1.0f);
  if (!t) return nullptr;
  ui::Canvas &cv = t->Begin();
  cv.Clear(ui::Rgb(0, 0));
  ui::DrawAppIcon(cv, 0, 0, (float)size);
  std::vector<uint8_t> bgra;
  if (!t->End() || !t->Pixels(bgra)) return nullptr;
  std::vector<uint8_t> mask((size_t)size * size / 8, 0);
  ICONINFO ii = {};
  ii.fIcon = TRUE;
  ii.hbmMask = CreateBitmap(size, size, 1, 1, mask.data());
  ii.hbmColor = CreateBitmap(size, size, 1, 32, bgra.data());
  HICON icon = CreateIconIndirect(&ii);
  DeleteObject(ii.hbmMask);
  DeleteObject(ii.hbmColor);
  return icon;
}

class Window {
 public:
  Window(AppHost &host, const WindowHooks &hooks) : host_(host), hooks_(hooks) {
    app_.ShowTab(hooks.initial_tab);
    t0_ = std::chrono::steady_clock::now();
  }

  bool Create() {
    HINSTANCE inst = GetModuleHandleW(nullptr);
    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof wc;
    wc.lpfnWndProc = &Window::Proc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hIcon = MakeIcon(64);
    wc.hIconSm = MakeIcon(32);
    wc.lpszClassName = kClassName;
    RegisterClassExW(&wc);

    UINT dpi = GetDpiForSystem();
    RECT rc = {0, 0, MulDiv((int)ui::theme::kWindowWidth, (int)dpi, 96),
               MulDiv((int)ui::theme::kWindowHeight, (int)dpi, 96)};
    DWORD style = WS_OVERLAPPEDWINDOW;
    AdjustWindowRectExForDpi(&rc, style, FALSE, 0, dpi);
    std::wstring title = Wide(pages::Str("app.title"));
    hwnd_ = CreateWindowExW(0, kClassName, title.c_str(), style, CW_USEDEFAULT, CW_USEDEFAULT, rc.right - rc.left,
                            rc.bottom - rc.top, nullptr, nullptr, inst, this);
    if (!hwnd_) return false;
    // The system DPI can differ from the DPI of the monitor the window opened on.
    UINT wdpi = GetDpiForWindow(hwnd_);
    if (wdpi != dpi) {
      RECT r2 = {0, 0, MulDiv((int)ui::theme::kWindowWidth, (int)wdpi, 96),
                 MulDiv((int)ui::theme::kWindowHeight, (int)wdpi, 96)};
      AdjustWindowRectExForDpi(&r2, style, FALSE, 0, wdpi);
      SetWindowPos(hwnd_, nullptr, 0, 0, r2.right - r2.left, r2.bottom - r2.top, SWP_NOMOVE | SWP_NOZORDER);
    }
    target_ = ui::CreateWindowTarget(hwnd_);
    if (!target_) return false;
    if (hooks_.on_created) hooks_.on_created(hwnd_);
    if (!hooks_.start_hidden) ShowWindow(hwnd_, SW_SHOWNORMAL);
    SetTimer(hwnd_, kTimerId, kTimerMs, nullptr);
    return true;
  }

 private:
  static LRESULT CALLBACK Proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    Window *self = reinterpret_cast<Window *>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (msg == WM_NCCREATE) {
      self = static_cast<Window *>(reinterpret_cast<CREATESTRUCTW *>(lp)->lpCreateParams);
      SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
      self->hwnd_ = hwnd;
    }
    if (self) return self->Handle(msg, wp, lp);
    return DefWindowProcW(hwnd, msg, wp, lp);
  }

  float Scale() const {
    RECT rc;
    GetClientRect(hwnd_, &rc);
    float w = (float)(rc.right - rc.left);
    return w > 0 ? w / ui::theme::kPageWidth : 1.0f;
  }

  float PageHeight() const {
    RECT rc;
    GetClientRect(hwnd_, &rc);
    return (float)(rc.bottom - rc.top) / Scale();
  }

  double Now() const {
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0_).count();
  }

  void Redraw() { InvalidateRect(hwnd_, nullptr, FALSE); }

  void Paint() {
    PAINTSTRUCT ps;
    BeginPaint(hwnd_, &ps);
    app_.page_h = PageHeight();
    ui::Canvas &cv = target_->Begin(Scale());
    app_.Draw(cv, host_.Model(), Now());
    if (!target_->End()) Redraw();
    EndPaint(hwnd_, &ps);
  }

  void Run(const std::vector<pages::Command> &cmds) {
    for (const pages::Command &c : cmds) host_.OnCommand(c);
    Redraw();
  }

  void Point(LPARAM lp, float &x, float &y) const {
    float s = Scale();
    x = (float)GET_X_LPARAM(lp) / s;
    y = (float)GET_Y_LPARAM(lp) / s;
  }

  void Paste() {
    if (!OpenClipboard(hwnd_)) return;
    HANDLE h = GetClipboardData(CF_UNICODETEXT);
    if (h) {
      const wchar_t *w = static_cast<const wchar_t *>(GlobalLock(h));
      if (w) {
        app_.Paste(Utf8(w, (int)wcslen(w)));
        GlobalUnlock(h);
      }
    }
    CloseClipboard();
  }

  LRESULT Handle(UINT msg, WPARAM wp, LPARAM lp) {
    ui::Canvas &measure = ui::MeasureCanvas();
    pages::PageModel &model = host_.Model();
    switch (msg) {
      case WM_PAINT:
        Paint();
        return 0;
      case WM_ERASEBKGND:
        return 1;
      case WM_SIZE:
        if (target_) target_->Resize(LOWORD(lp), HIWORD(lp));
        Redraw();
        return 0;
      case WM_DPICHANGED: {
        const RECT *r = reinterpret_cast<const RECT *>(lp);
        SetWindowPos(hwnd_, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top,
                     SWP_NOZORDER | SWP_NOACTIVATE);
        return 0;
      }
      case WM_TIMER:
        if (wp == kTimerId) {
          host_.ShowingTab(app_.ui.tab, IsWindowVisible(hwnd_) && !IsIconic(hwnd_));
          bool changed = host_.Poll();
          app_.page_h = PageHeight();
          if (changed || app_.Animated(model, measure)) Redraw();
          if (hooks_.on_poll) hooks_.on_poll(hwnd_);
          return 0;
        }
        break;
      case WM_MOUSEMOVE: {
        if (!tracking_) {
          TRACKMOUSEEVENT tme = {sizeof tme, TME_LEAVE, hwnd_, 0};
          TrackMouseEvent(&tme);
          tracking_ = true;
        }
        float x, y;
        Point(lp, x, y);
        app_.MouseMove(x, y);
        Redraw();
        return 0;
      }
      case WM_MOUSELEAVE:
        tracking_ = false;
        app_.MouseLeave();
        Redraw();
        return 0;
      case WM_LBUTTONDOWN: {
        SetCapture(hwnd_);
        float x, y;
        Point(lp, x, y);
        app_.page_h = PageHeight();
        app_.MouseDown(model, measure, x, y);
        Redraw();
        return 0;
      }
      case WM_LBUTTONUP: {
        ReleaseCapture();
        float x, y;
        Point(lp, x, y);
        app_.page_h = PageHeight();
        Run(app_.MouseUp(model, measure, x, y));
        return 0;
      }
      case WM_MOUSEWHEEL:
        app_.page_h = PageHeight();
        app_.Wheel(model, measure, (float)GET_WHEEL_DELTA_WPARAM(wp) / WHEEL_DELTA);
        Redraw();
        return 0;
      case WM_SETCURSOR:
        if (LOWORD(lp) == HTCLIENT) {
          POINT p;
          GetCursorPos(&p);
          ScreenToClient(hwnd_, &p);
          float s = Scale();
          app_.page_h = PageHeight();
          pages::Cursor c = app_.CursorAt(model, measure, (float)p.x / s, (float)p.y / s);
          SetCursor(LoadCursor(nullptr, c == pages::Cursor::IBeam ? IDC_IBEAM
                                        : c == pages::Cursor::Hand ? IDC_HAND
                                                                   : IDC_ARROW));
          return TRUE;
        }
        break;
      case WM_KEYDOWN: {
        bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
        if (ctrl && wp == 'V') {
          Paste();
          Redraw();
          return 0;
        }
        pages::Key k;
        switch (wp) {
          case VK_LEFT: k = pages::Key::Left; break;
          case VK_RIGHT: k = pages::Key::Right; break;
          case VK_HOME: k = pages::Key::Home; break;
          case VK_END: k = pages::Key::End; break;
          case VK_BACK: k = pages::Key::Backspace; break;
          case VK_DELETE: k = pages::Key::Delete; break;
          case VK_RETURN: k = pages::Key::Enter; break;
          case VK_ESCAPE: k = pages::Key::Escape; break;
          default: return 0;
        }
        Run(app_.KeyDown(model, measure, k));
        return 0;
      }
      case WM_CHAR: {
        wchar_t ch = (wchar_t)wp;
        if (ch >= 0xD800 && ch <= 0xDBFF) {
          high_surrogate_ = ch;
          return 0;
        }
        if (ch < 0x20 || ch == 0x7F) return 0;
        if (ch >= 0xDC00 && ch <= 0xDFFF) {
          if (!high_surrogate_) return 0;
          wchar_t pair[2] = {high_surrogate_, ch};
          high_surrogate_ = 0;
          app_.TypeText(Utf8(pair, 2));
        } else {
          app_.TypeText(Utf8(&ch, 1));
        }
        Redraw();
        return 0;
      }
      case WM_DESTROY:
        KillTimer(hwnd_, kTimerId);
        PostQuitMessage(0);
        return 0;
      default:
        break;
    }
    if (hooks_.on_message && hooks_.on_message(hwnd_, msg, (uintptr_t)wp, (intptr_t)lp)) return 0;
    return DefWindowProcW(hwnd_, msg, wp, lp);
  }

  AppHost &host_;
  WindowHooks hooks_;
  HWND hwnd_ = nullptr;
  pages::PageApp app_;
  std::unique_ptr<ui::WindowTarget> target_;
  std::chrono::steady_clock::time_point t0_;
  bool tracking_ = false;
  wchar_t high_surrogate_ = 0;
};

}  // namespace

int RunWindow(AppHost &host, const WindowHooks &hooks) {
  SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
  Window w(host, hooks);
  if (!w.Create()) {
    std::fprintf(stderr, "window: cannot create the window\n");
    return 1;
  }
  MSG msg;
  while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
    TranslateMessage(&msg);
    DispatchMessageW(&msg);
  }
  return (int)msg.wParam;
}

void ShowAppWindow(void *native, bool activate) {
  HWND hwnd = static_cast<HWND>(native);
  if (!hwnd) return;
  if (IsIconic(hwnd)) ShowWindow(hwnd, SW_RESTORE);
  ShowWindow(hwnd, activate ? SW_SHOW : SW_SHOWNOACTIVATE);
  if (activate) SetForegroundWindow(hwnd);
}

bool OpenExternal(const std::string &path) {
  std::wstring w = Wide(path);
  return (INT_PTR)ShellExecuteW(nullptr, L"open", w.c_str(), nullptr, nullptr, SW_SHOWNORMAL) > 32;
}

void AttachParentConsole() {
  // A standard handle the parent redirected to a file or pipe stays in place.
  auto redirected = [](DWORD which) {
    HANDLE h = GetStdHandle(which);
    return h != nullptr && h != INVALID_HANDLE_VALUE && GetFileType(h) != FILE_TYPE_UNKNOWN;
  };
  bool out = redirected(STD_OUTPUT_HANDLE), err = redirected(STD_ERROR_HANDLE);
  if (out && err) return;
  if (AttachConsole(ATTACH_PARENT_PROCESS)) {
    FILE *f = nullptr;
    if (!out) freopen_s(&f, "CONOUT$", "w", stdout);
    if (!err) freopen_s(&f, "CONOUT$", "w", stderr);
  }
}

}  // namespace lhsync
