// Dashboard overlay.
#include "app/overlay.h"

#include <chrono>
#include <memory>
#include <vector>

#include "app/overlay_surface.h"
#include "app/pages/page_app.h"
#include "app/service_host.h"
#include "third_party/openvr/headers/openvr.h"

namespace lhsync {
namespace overlay {

static_assert(kEvMouseMove == vr::VREvent_MouseMove, "VREvent_MouseMove");
static_assert(kEvMouseButtonDown == vr::VREvent_MouseButtonDown, "VREvent_MouseButtonDown");
static_assert(kEvMouseButtonUp == vr::VREvent_MouseButtonUp, "VREvent_MouseButtonUp");
static_assert(kEvFocusLeave == vr::VREvent_FocusLeave, "VREvent_FocusLeave");
static_assert(kEvScrollDiscrete == vr::VREvent_ScrollDiscrete, "VREvent_ScrollDiscrete");
static_assert(kEvScrollSmooth == vr::VREvent_ScrollSmooth, "VREvent_ScrollSmooth");
static_assert(kEvOverlayShown == vr::VREvent_OverlayShown, "VREvent_OverlayShown");
static_assert(kEvOverlayHidden == vr::VREvent_OverlayHidden, "VREvent_OverlayHidden");
static_assert(kEvQuit == vr::VREvent_Quit, "VREvent_Quit");

namespace {

double Now() {
  using namespace std::chrono;
  return duration<double>(steady_clock::now().time_since_epoch()).count();
}

}  // namespace

struct Overlay::Impl {
  bool up = false;
  double last_attempt = -1e9;
  double last_draw = -1e9;
  double t0 = Now();
  bool dirty = true;
  bool visible = false;
  vr::VROverlayHandle_t main = vr::k_ulOverlayHandleInvalid;
  vr::VROverlayHandle_t thumb = vr::k_ulOverlayHandleInvalid;
  std::unique_ptr<PageSurface> surface;
  pages::PageApp app;

  bool Init() {
    vr::EVRInitError err = vr::VRInitError_None;
    vr::VR_Init(&err, vr::VRApplication_Overlay);
    if (err != vr::VRInitError_None) return false;
    if (vr::VROverlay()->CreateDashboardOverlay(kKey, kName, &main, &thumb) != vr::VROverlayError_None) {
      vr::VR_Shutdown();
      return false;
    }
    TextureSize ts = PageTextureSize();
    vr::VROverlay()->SetOverlayWidthInMeters(main, kWidthMeters);
    vr::VROverlay()->SetOverlayInputMethod(main, vr::VROverlayInputMethod_Mouse);
    vr::HmdVector2_t scale{(float)ts.width, (float)ts.height};
    vr::VROverlay()->SetOverlayMouseScale(main, &scale);
    vr::VROverlay()->SetOverlayFlag(main, vr::VROverlayFlags_SendVRDiscreteScrollEvents, true);
    std::vector<uint8_t> rgba;
    if (ThumbnailRgba(rgba)) vr::VROverlay()->SetOverlayRaw(thumb, rgba.data(), kThumbSize, kThumbSize, 4);
    surface = CreatePageSurface(ts);
    app.page_h = (float)ts.height;
    up = true;
    dirty = true;
    return true;
  }

  void Shutdown() {
    surface.reset();
    if (up) vr::VR_Shutdown();
    up = false;
    main = thumb = vr::k_ulOverlayHandleInvalid;
  }

  void Pump(ServiceHost &host) {
    vr::VREvent_t ev;
    while (vr::VRSystem()->PollNextEvent(&ev, sizeof ev))
      if (ev.eventType == vr::VREvent_Quit) {
        vr::VRSystem()->AcknowledgeQuit_Exiting();
        Shutdown();
        return;
      }
    pages::PageModel &model = host.Model();
    ui::Canvas &measure = ui::MeasureCanvas();
    while (vr::VROverlay()->PollNextOverlayEvent(main, &ev, sizeof ev)) {
      Input in = MapEvent(ev.eventType, ev.data.mouse.x, ev.data.mouse.y, ev.data.scroll.ydelta, app.page_h);
      switch (in.kind) {
        case InputKind::Move: app.MouseMove(in.x, in.y); break;
        case InputKind::Down: app.MouseDown(model, measure, in.x, in.y); break;
        case InputKind::Up:
          for (const pages::Command &c : app.MouseUp(model, measure, in.x, in.y)) host.OnCommand(c);
          break;
        case InputKind::Scroll: app.Wheel(model, measure, in.notches); break;
        case InputKind::Leave: app.MouseLeave(); break;
        default: break;
      }
      if (in.kind != InputKind::None) dirty = true;
    }
    visible = vr::VROverlay()->IsOverlayVisible(main);
    host.OverlayShowingTab(app.ui.tab, visible);
  }

  void Draw(ServiceHost &host) {
    double now = Now();
    pages::PageModel &model = host.Model();
    if (app.Animated(model, ui::MeasureCanvas())) dirty = true;
    if (!DrawDue(now, last_draw, visible, dirty) || !surface) return;
    if (!surface->Present(main, [&](ui::Canvas &cv) { app.Draw(cv, model, now - t0); })) return;
    last_draw = now;
    dirty = false;
  }
};

Overlay::Overlay() : impl_(std::make_unique<Impl>()) {}
Overlay::~Overlay() { Shutdown(); }

void Overlay::Tick(ServiceHost &host, bool allowed) {
  Impl &d = *impl_;
  if (!allowed) {
    if (d.up) d.Shutdown();
    return;
  }
  if (!d.up) {
    double now = Now();
    if (!InitDue(now, d.last_attempt)) return;
    d.last_attempt = now;
    if (!d.Init()) return;
  }
  d.Pump(host);
  if (d.up) d.Draw(host);
}

void Overlay::Shutdown() { impl_->Shutdown(); }

bool Overlay::connected() const { return impl_->up; }

}  // namespace overlay
}  // namespace lhsync
