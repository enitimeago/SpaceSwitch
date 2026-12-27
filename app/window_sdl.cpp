// Desktop window (Linux): SDL2 window, the page drawn by the software canvas into a streaming texture, mouse, wheel,
// keyboard and clipboard input.
#include <SDL2/SDL.h>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

#include "app/pages/page_app.h"
#include "app/pages/strings.h"
#include "app/window.h"
#include "platform/process.h"
#include "ui/canvas_soft.h"
#include "ui/icons.h"
#include "ui/theme.h"

namespace lhsync {

namespace {

constexpr unsigned kMsgClose = 0x0010;
constexpr uint32_t kTickMs = 33;
constexpr int kIconSize = 64;  // px

float DisplayScale() {
  float ddpi = 0, hdpi = 0, vdpi = 0;
  if (SDL_GetDisplayDPI(0, &ddpi, &hdpi, &vdpi) != 0 || !(hdpi > 0)) return 1.0f;
  float s = std::round(hdpi / 96.0f * 4.0f) / 4.0f;
  return s < 1.0f ? 1.0f : (s > 4.0f ? 4.0f : s);
}

class Window {
 public:
  Window(AppHost &host, const WindowHooks &hooks) : host_(host), hooks_(hooks) {
    app_.ShowTab(hooks.initial_tab);
    t0_ = std::chrono::steady_clock::now();
  }

  ~Window() {
    if (tex_) SDL_DestroyTexture(tex_);
    if (ren_) SDL_DestroyRenderer(ren_);
    if (win_) SDL_DestroyWindow(win_);
    for (SDL_Cursor *c : {arrow_, hand_, ibeam_})
      if (c) SDL_FreeCursor(c);
  }

  bool Create() {
    if (SDL_InitSubSystem(SDL_INIT_VIDEO) != 0) {
      std::fprintf(stderr, "window: no video device: %s\n", SDL_GetError());
      return false;
    }
    float s = DisplayScale();
    int w = (int)std::lround(ui::theme::kWindowWidth * s), h = (int)std::lround(ui::theme::kWindowHeight * s);
    Uint32 flags = SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI | (hooks_.start_hidden ? SDL_WINDOW_HIDDEN : 0);
    std::string title = pages::Str("app.title");
    win_ = SDL_CreateWindow(title.c_str(), SDL_WINDOWPOS_UNDEFINED, SDL_WINDOWPOS_UNDEFINED, w, h, flags);
    if (!win_) {
      std::fprintf(stderr, "window: cannot create the window: %s\n", SDL_GetError());
      return false;
    }
    ren_ = SDL_CreateRenderer(win_, -1, 0);
    if (!ren_) ren_ = SDL_CreateRenderer(win_, -1, SDL_RENDERER_SOFTWARE);
    if (!ren_) {
      std::fprintf(stderr, "window: no renderer: %s\n", SDL_GetError());
      return false;
    }
    target_ = ui::CreateSoftTarget(w, h);
    if (!target_) return false;
    arrow_ = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_ARROW);
    hand_ = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_HAND);
    ibeam_ = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_IBEAM);
    SetIcon();
    SDL_StartTextInput();
    if (hooks_.on_created) hooks_.on_created(win_);
    return true;
  }

  int Loop() {
    uint32_t next_tick = SDL_GetTicks();
    for (;;) {
      uint32_t now = SDL_GetTicks();
      int wait = (int)(next_tick - now);
      SDL_Event e;
      bool got = wait > 0 ? SDL_WaitEventTimeout(&e, wait) != 0 : SDL_PollEvent(&e) != 0;
      while (got) {
        if (e.type == SDL_QUIT) return 0;
        Handle(e);
        got = SDL_PollEvent(&e) != 0;
      }
      if ((int)(SDL_GetTicks() - next_tick) >= 0) {
        next_tick = SDL_GetTicks() + kTickMs;
        Tick();
      }
      if (dirty_ && Visible()) Paint();
    }
  }

  SDL_Window *native() const { return win_; }

 private:
  bool Visible() const {
    Uint32 f = SDL_GetWindowFlags(win_);
    return (f & SDL_WINDOW_SHOWN) && !(f & (SDL_WINDOW_HIDDEN | SDL_WINDOW_MINIMIZED));
  }

  void OutputSize(int &w, int &h) const {
    if (SDL_GetRendererOutputSize(ren_, &w, &h) != 0 || w <= 0 || h <= 0) SDL_GetWindowSize(win_, &w, &h);
  }

  // Device pixels per page unit, and the factor from window coordinates to device pixels.
  float Scale() const {
    int w = 0, h = 0;
    OutputSize(w, h);
    return w > 0 ? (float)w / ui::theme::kPageWidth : 1.0f;
  }

  float PixelRatio() const {
    int ow = 0, oh = 0, ww = 0, wh = 0;
    OutputSize(ow, oh);
    SDL_GetWindowSize(win_, &ww, &wh);
    return ww > 0 ? (float)ow / (float)ww : 1.0f;
  }

  float PageHeight() const {
    int w = 0, h = 0;
    OutputSize(w, h);
    return (float)h / Scale();
  }

  void Point(int wx, int wy, float &x, float &y) const {
    float k = PixelRatio() / Scale();
    x = (float)wx * k;
    y = (float)wy * k;
  }

  double Now() const { return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0_).count(); }

  void SetIcon() {
    std::unique_ptr<ui::SoftTarget> t = ui::CreateSoftTarget(kIconSize, kIconSize);
    if (!t) return;
    ui::Canvas &cv = t->Begin(1.0f);
    cv.Clear(ui::Rgb(0, 0));
    ui::DrawAppIcon(cv, 0, 0, (float)kIconSize);
    t->End();
    SDL_Surface *s = SDL_CreateRGBSurfaceWithFormatFrom((void *)t->Data(), kIconSize, kIconSize, 32, kIconSize * 4,
                                                        SDL_PIXELFORMAT_ARGB8888);
    if (!s) return;
    SDL_SetWindowIcon(win_, s);
    SDL_FreeSurface(s);
  }

  void Paint() {
    int w = 0, h = 0;
    OutputSize(w, h);
    target_->Resize(w, h);
    if (!tex_ || tex_w_ != w || tex_h_ != h) {
      if (tex_) SDL_DestroyTexture(tex_);
      tex_ = SDL_CreateTexture(ren_, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, w, h);
      tex_w_ = w;
      tex_h_ = h;
      if (!tex_) return;
    }
    app_.page_h = PageHeight();
    ui::Canvas &cv = target_->Begin(Scale());
    app_.Draw(cv, host_.Model(), Now());
    target_->End();
    SDL_UpdateTexture(tex_, nullptr, target_->Data(), w * 4);
    SDL_RenderClear(ren_);
    SDL_RenderCopy(ren_, tex_, nullptr, nullptr);
    SDL_RenderPresent(ren_);
    dirty_ = false;
  }

  void Tick() {
    ui::Canvas &measure = ui::MeasureCanvas();
    host_.ShowingTab(app_.ui.tab, Visible());
    bool changed = host_.Poll();
    app_.page_h = PageHeight();
    if (changed || app_.Animated(host_.Model(), measure)) dirty_ = true;
    if (hooks_.on_poll) hooks_.on_poll(win_);
  }

  void Run(const std::vector<pages::Command> &cmds) {
    for (const pages::Command &c : cmds) host_.OnCommand(c);
    dirty_ = true;
  }

  void UpdateCursor(float x, float y) {
    pages::Cursor c = app_.CursorAt(host_.Model(), ui::MeasureCanvas(), x, y);
    SDL_Cursor *want = c == pages::Cursor::IBeam ? ibeam_ : c == pages::Cursor::Hand ? hand_ : arrow_;
    if (want && want != SDL_GetCursor()) SDL_SetCursor(want);
  }

  void Handle(const SDL_Event &e) {
    ui::Canvas &measure = ui::MeasureCanvas();
    pages::PageModel &model = host_.Model();
    switch (e.type) {
      case SDL_WINDOWEVENT:
        switch (e.window.event) {
          case SDL_WINDOWEVENT_CLOSE:
            if (hooks_.on_message && hooks_.on_message(win_, kMsgClose, 0, 0)) break;
            {
              SDL_Event q;
              q.type = SDL_QUIT;
              SDL_PushEvent(&q);
            }
            break;
          case SDL_WINDOWEVENT_LEAVE:
            app_.MouseLeave();
            dirty_ = true;
            break;
          default:
            dirty_ = true;
            break;
        }
        break;
      case SDL_MOUSEMOTION: {
        float x, y;
        Point(e.motion.x, e.motion.y, x, y);
        app_.MouseMove(x, y);
        app_.page_h = PageHeight();
        UpdateCursor(x, y);
        dirty_ = true;
        break;
      }
      case SDL_MOUSEBUTTONDOWN:
        if (e.button.button == SDL_BUTTON_LEFT) {
          float x, y;
          Point(e.button.x, e.button.y, x, y);
          app_.page_h = PageHeight();
          app_.MouseDown(model, measure, x, y);
          dirty_ = true;
        }
        break;
      case SDL_MOUSEBUTTONUP:
        if (e.button.button == SDL_BUTTON_LEFT) {
          float x, y;
          Point(e.button.x, e.button.y, x, y);
          app_.page_h = PageHeight();
          Run(app_.MouseUp(model, measure, x, y));
        }
        break;
      case SDL_MOUSEWHEEL: {
        float notches = e.wheel.preciseY;
        if (e.wheel.direction == SDL_MOUSEWHEEL_FLIPPED) notches = -notches;
        app_.page_h = PageHeight();
        app_.Wheel(model, measure, notches);
        dirty_ = true;
        break;
      }
      case SDL_KEYDOWN: {
        SDL_Keycode k = e.key.keysym.sym;
        if ((e.key.keysym.mod & KMOD_CTRL) && k == SDLK_v) {
          char *text = SDL_GetClipboardText();
          if (text) {
            app_.Paste(text);
            SDL_free(text);
          }
          dirty_ = true;
          break;
        }
        pages::Key key;
        switch (k) {
          case SDLK_LEFT: key = pages::Key::Left; break;
          case SDLK_RIGHT: key = pages::Key::Right; break;
          case SDLK_HOME: key = pages::Key::Home; break;
          case SDLK_END: key = pages::Key::End; break;
          case SDLK_BACKSPACE: key = pages::Key::Backspace; break;
          case SDLK_DELETE: key = pages::Key::Delete; break;
          case SDLK_RETURN:
          case SDLK_KP_ENTER: key = pages::Key::Enter; break;
          case SDLK_ESCAPE: key = pages::Key::Escape; break;
          default: return;
        }
        Run(app_.KeyDown(model, measure, key));
        break;
      }
      case SDL_TEXTINPUT:
        app_.TypeText(e.text.text);
        dirty_ = true;
        break;
      default:
        break;
    }
  }

  AppHost &host_;
  WindowHooks hooks_;
  pages::PageApp app_;
  SDL_Window *win_ = nullptr;
  SDL_Renderer *ren_ = nullptr;
  SDL_Texture *tex_ = nullptr;
  int tex_w_ = 0, tex_h_ = 0;
  std::unique_ptr<ui::SoftTarget> target_;
  SDL_Cursor *arrow_ = nullptr, *hand_ = nullptr, *ibeam_ = nullptr;
  std::chrono::steady_clock::time_point t0_;
  bool dirty_ = true;
};

// Poll and on_poll every 33 ms without a window, until an SDL_QUIT event.
int Headless(AppHost &host, const WindowHooks &hooks) {
  host.ShowingTab(hooks.initial_tab, false);
  for (;;) {
    SDL_Event e;
    while (SDL_PollEvent(&e))
      if (e.type == SDL_QUIT) return 0;
    host.Poll();
    if (hooks.on_poll) hooks.on_poll(nullptr);
    SDL_Delay(kTickMs);
  }
}

}  // namespace

int RunWindow(AppHost &host, const WindowHooks &hooks) {
  SDL_SetHint(SDL_HINT_VIDEO_X11_NET_WM_BYPASS_COMPOSITOR, "0");
  SDL_SetHint(SDL_HINT_MOUSE_FOCUS_CLICKTHROUGH, "1");
  if (SDL_Init(SDL_INIT_EVENTS) != 0) {
    std::fprintf(stderr, "window: SDL_Init failed: %s\n", SDL_GetError());
    return 1;
  }
  int rc;
  {
    Window w(host, hooks);
    if (w.Create()) {
      rc = w.Loop();
    } else if (hooks.start_hidden) {
      rc = Headless(host, hooks);
    } else {
      rc = 1;
    }
  }
  SDL_Quit();
  return rc;
}

void ShowAppWindow(void *native, bool activate) {
  SDL_Window *w = static_cast<SDL_Window *>(native);
  if (!w) return;
  SDL_ShowWindow(w);
  if (SDL_GetWindowFlags(w) & SDL_WINDOW_MINIMIZED) SDL_RestoreWindow(w);
  if (activate) SDL_RaiseWindow(w);
}

bool OpenExternal(const std::string &path) { return platform::OpenWithSystem(path); }

// Standard output and error stay as the parent process gave them.
void AttachParentConsole() {}

}  // namespace lhsync
