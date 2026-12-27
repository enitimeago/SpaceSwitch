// Direct2D and DirectWrite targets (Windows): a window, a DXGI surface, a WIC bitmap (ui/offscreen.h).
#pragma once
#include <memory>

#include "ui/canvas.h"

struct HWND__;
struct IDXGISurface;

namespace lhsync {
namespace ui {

// Drawing target of a window's client area. Page units map to device pixels by the scale given to Begin.
class WindowTarget {
 public:
  virtual ~WindowTarget() = default;
  // Client area size in device pixels.
  virtual void Resize(int width, int height) = 0;
  virtual Canvas &Begin(float scale) = 0;
  // false when the frame was lost (the device was reset); the next Begin recreates the target.
  virtual bool End() = 0;
};

std::unique_ptr<WindowTarget> CreateWindowTarget(HWND__ *hwnd);

// Drawing target of a DXGI surface (B8G8R8A8), such as a D3D11 texture shared with the SteamVR overlay.
class SurfaceTarget {
 public:
  virtual ~SurfaceTarget() = default;
  virtual Canvas &Begin(float scale) = 0;
  virtual bool End() = 0;
};

std::unique_ptr<SurfaceTarget> CreateSurfaceTarget(IDXGISurface *surface);



}  // namespace ui
}  // namespace lhsync
