// The page texture and the thumbnail of the dashboard overlay, per platform: overlay_win.cpp (D3D11 texture),
// overlay_linux.cpp (raw pixels).
#pragma once
#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

#include "app/overlay.h"
#include "third_party/openvr/headers/openvr.h"
#include "ui/canvas.h"

namespace lhsync {
namespace overlay {

class PageSurface {
 public:
  virtual ~PageSurface() = default;
  // Draws the page with draw and sets it as the texture of overlay. false: nothing was set.
  virtual bool Present(vr::VROverlayHandle_t overlay, const std::function<void(ui::Canvas &)> &draw) = 0;
};

// Called after VR_Init. nullptr: no surface.
std::unique_ptr<PageSurface> CreatePageSurface(const TextureSize &ts);
// The app icon, kThumbSize x kThumbSize, R G B A with straight alpha. false when it cannot be drawn.
bool ThumbnailRgba(std::vector<uint8_t> &rgba);

}  // namespace overlay
}  // namespace lhsync
