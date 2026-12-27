// Pure parts of the dashboard overlay (event mapping, texture size, drawing schedule, pixel format).
#include "app/overlay.h"
#include "ui/theme.h"

namespace lhsync {
namespace overlay {

TextureSize PageTextureSize() {
  TextureSize t;
  t.width = (int)ui::theme::kPageWidth;
  t.height = (int)ui::theme::kPageHeight;
  return t;
}

Input MapEvent(uint32_t type, float mouse_x, float mouse_y, float scroll_y, float texture_height) {
  Input in;
  switch (type) {
    case kEvMouseMove: in.kind = InputKind::Move; break;
    case kEvMouseButtonDown: in.kind = InputKind::Down; break;
    case kEvMouseButtonUp: in.kind = InputKind::Up; break;
    case kEvFocusLeave: in.kind = InputKind::Leave; return in;
    case kEvScrollDiscrete:
    case kEvScrollSmooth:
      in.kind = InputKind::Scroll;
      in.notches = scroll_y;
      return in;
    case kEvOverlayShown: in.kind = InputKind::Shown; return in;
    case kEvOverlayHidden: in.kind = InputKind::Hidden; return in;
    case kEvQuit: in.kind = InputKind::Quit; return in;
    default: return in;
  }
  in.x = mouse_x;
  in.y = texture_height - mouse_y;
  return in;
}

bool DrawDue(double now_s, double last_draw_s, bool visible, bool dirty) {
  if (!visible) return false;
  double since = now_s - last_draw_s;
  return dirty ? since >= kInputFrameS : since >= kRefreshS;
}

bool InitDue(double now_s, double last_attempt_s) { return now_s - last_attempt_s >= kInitRetryS; }

void BgraToRgba(const std::vector<uint8_t> &bgra, std::vector<uint8_t> &rgba) {
  rgba.resize(bgra.size() / 4 * 4);
  for (size_t i = 0; i + 3 < bgra.size(); i += 4) {
    unsigned b = bgra[i], g = bgra[i + 1], r = bgra[i + 2], a = bgra[i + 3];
    if (a != 0 && a != 255) {
      r = (r * 255 + a / 2) / a;
      g = (g * 255 + a / 2) / a;
      b = (b * 255 + a / 2) / a;
      if (r > 255) r = 255;
      if (g > 255) g = 255;
      if (b > 255) b = 255;
    }
    rgba[i] = (uint8_t)r;
    rgba[i + 1] = (uint8_t)g;
    rgba[i + 2] = (uint8_t)b;
    rgba[i + 3] = (uint8_t)a;
  }
}

}  // namespace overlay
}  // namespace lhsync
