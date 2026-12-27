// Dashboard overlay, Windows: the page on two D3D11 textures (Direct2D surface targets), drawn alternately.
#include <windows.h>
#include <d3d11.h>
#include <dxgi.h>

#include "app/overlay_surface.h"
#include "ui/canvas_d2d.h"
#include "ui/icons.h"
#include "ui/offscreen.h"

namespace lhsync {
namespace overlay {

namespace {

template <class T>
void Release(T *&p) {
  if (p) p->Release();
  p = nullptr;
}

class D3DSurface : public PageSurface {
 public:
  explicit D3DSurface(const TextureSize &ts) {
    int32_t adapter_index = -1;
    vr::VRSystem()->GetDXGIOutputInfo(&adapter_index);
    IDXGIFactory1 *factory = nullptr;
    IDXGIAdapter1 *adapter = nullptr;
    if (adapter_index >= 0 && SUCCEEDED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), (void **)&factory)))
      factory->EnumAdapters1((UINT)adapter_index, &adapter);
    D3D11CreateDevice(adapter, adapter ? D3D_DRIVER_TYPE_UNKNOWN : D3D_DRIVER_TYPE_HARDWARE, nullptr,
                      D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0, D3D11_SDK_VERSION, &dev_, nullptr, &ctx_);
    Release(adapter);
    Release(factory);
    if (!dev_) return;
    D3D11_TEXTURE2D_DESC td{};
    td.Width = (UINT)ts.width;
    td.Height = (UINT)ts.height;
    td.MipLevels = td.ArraySize = 1;
    td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    for (int i = 0; i < 2; i++) {
      if (FAILED(dev_->CreateTexture2D(&td, nullptr, &tex_[i]))) continue;
      if (FAILED(tex_[i]->QueryInterface(__uuidof(IDXGISurface), (void **)&surface_[i]))) continue;
      target_[i] = ui::CreateSurfaceTarget(surface_[i]);
    }
  }

  ~D3DSurface() override {
    for (int i = 0; i < 2; i++) {
      target_[i].reset();
      Release(surface_[i]);
      Release(tex_[i]);
    }
    Release(ctx_);
    Release(dev_);
  }

  bool Present(vr::VROverlayHandle_t overlay, const std::function<void(ui::Canvas &)> &draw) override {
    int i = flip_ ^= 1;
    if (!target_[i]) return false;
    draw(target_[i]->Begin(1.0f));
    if (!target_[i]->End()) return false;
    ctx_->Flush();
    vr::Texture_t vt{tex_[i], vr::TextureType_DirectX, vr::ColorSpace_Gamma};
    vr::VROverlay()->SetOverlayTexture(overlay, &vt);
    return true;
  }

 private:
  ID3D11Device *dev_ = nullptr;
  ID3D11DeviceContext *ctx_ = nullptr;
  ID3D11Texture2D *tex_[2] = {};
  IDXGISurface *surface_[2] = {};
  std::unique_ptr<ui::SurfaceTarget> target_[2];
  int flip_ = 0;
};

}  // namespace

std::unique_ptr<PageSurface> CreatePageSurface(const TextureSize &ts) { return std::make_unique<D3DSurface>(ts); }

bool ThumbnailRgba(std::vector<uint8_t> &rgba) {
  std::unique_ptr<ui::OffscreenTarget> t = ui::CreateOffscreenTarget(kThumbSize, kThumbSize, 1.0f);
  if (!t) return false;
  ui::Canvas &cv = t->Begin();
  cv.Clear(ui::Rgb(0, 0));
  ui::DrawAppIcon(cv, 0, 0, (float)kThumbSize);
  std::vector<uint8_t> bgra;
  if (!t->End() || !t->Pixels(bgra)) return false;
  BgraToRgba(bgra, rgba);
  return true;
}

}  // namespace overlay
}  // namespace lhsync
