// Dashboard overlay, Linux: the page drawn by the software canvas and set as raw pixels, and the OpenVR client
// functions (vrclient.so of the runtime) in place of libopenvr_api.so.
#include <dlfcn.h>

#include <cstdlib>
#include <mutex>
#include <string>

#include "app/overlay_surface.h"
#include "core/util/files.h"
#include "core/util/json.h"
#include "platform/paths.h"
#include "ui/canvas_soft.h"
#include "ui/icons.h"

// ---------------------------------------------------------------------------------------------------------------------
// OpenVR client loader

namespace lhsync {
namespace openvr_client {
// vrclient.so's core interface (IVRClientCore_003 of the OpenVR runtime), in vtable order.
class IVRClientCore {
 public:
  virtual vr::EVRInitError Init(vr::EVRApplicationType type, const char *startup_info) = 0;
  virtual void Cleanup() = 0;
  virtual vr::EVRInitError IsInterfaceVersionValid(const char *version) = 0;
  virtual void *GetGenericInterface(const char *name_and_version, vr::EVRInitError *error) = 0;
  virtual bool BIsHmdPresent() = 0;
  virtual const char *GetEnglishStringForHmdError(vr::EVRInitError error) = 0;
  virtual const char *GetIDForVRInitError(vr::EVRInitError error) = 0;

 protected:
  ~IVRClientCore() = default;
};
}  // namespace openvr_client
}  // namespace lhsync

namespace {

using lhsync::openvr_client::IVRClientCore;
constexpr const char *kClientCoreVersion = "IVRClientCore_003";
using ClientCoreFactory = void *(*)(const char *interface_name, int *return_code);

struct ClientState {
  std::mutex mu;
  void *lib = nullptr;
  IVRClientCore *core = nullptr;
  uint32_t token = 0;
};

ClientState &Client() {
  static ClientState s;
  return s;
}

std::string RuntimePath() {
  if (const char *o = std::getenv("VR_OVERRIDE"))
    if (*o) return o;
  std::string text;
  if (!lhsync::ReadFile(lhsync::platform::OpenVrPathsFile(), text)) return std::string();
  lhsync::JVal root;
  if (!lhsync::JParse(text, root)) return std::string();
  const lhsync::JVal *r = root.get("runtime");
  if (!r || r->t != lhsync::JVal::Arr || r->a.empty() || r->a[0].t != lhsync::JVal::Str) return std::string();
  return r->a[0].s;
}

}  // namespace

// Definitions of the functions openvr.h declares in namespace vr with C linkage.
namespace vr {

uint32_t VR_InitInternal2(vr::EVRInitError *error, vr::EVRApplicationType type, const char *startup_info) {
  ClientState &s = Client();
  std::lock_guard<std::mutex> lock(s.mu);
  vr::EVRInitError e = vr::VRInitError_None;
  if (!s.core) {
    std::string runtime = RuntimePath();
    if (runtime.empty()) {
      e = vr::VRInitError_Init_PathRegistryNotFound;
    } else {
      if (!s.lib) s.lib = dlopen((runtime + "/bin/linux64/vrclient.so").c_str(), RTLD_NOW | RTLD_LOCAL);
      auto factory = s.lib ? reinterpret_cast<ClientCoreFactory>(dlsym(s.lib, "VRClientCoreFactory")) : nullptr;
      int rc = 0;
      s.core = factory ? static_cast<IVRClientCore *>(factory(kClientCoreVersion, &rc)) : nullptr;
      if (!s.lib)
        e = vr::VRInitError_Init_InstallationNotFound;
      else if (!s.core)
        e = vr::VRInitError_Init_FactoryNotFound;
      else
        e = s.core->Init(type, startup_info);
      if (e != vr::VRInitError_None && s.core) {
        s.core->Cleanup();
        s.core = nullptr;
      }
    }
  }
  if (e == vr::VRInitError_None) s.token++;
  if (error) *error = e;
  return s.token;
}

void VR_ShutdownInternal() {
  ClientState &s = Client();
  std::lock_guard<std::mutex> lock(s.mu);
  if (s.core) s.core->Cleanup();
  s.core = nullptr;
  s.token++;
}

void *VR_GetGenericInterface(const char *version, vr::EVRInitError *error) {
  ClientState &s = Client();
  std::lock_guard<std::mutex> lock(s.mu);
  if (!s.core) {
    if (error) *error = vr::VRInitError_Init_NotInitialized;
    return nullptr;
  }
  return s.core->GetGenericInterface(version, error);
}

bool VR_IsInterfaceVersionValid(const char *version) {
  ClientState &s = Client();
  std::lock_guard<std::mutex> lock(s.mu);
  return s.core && s.core->IsInterfaceVersionValid(version) == vr::VRInitError_None;
}

uint32_t VR_GetInitToken() {
  ClientState &s = Client();
  std::lock_guard<std::mutex> lock(s.mu);
  return s.token;
}

}  // namespace vr

// ---------------------------------------------------------------------------------------------------------------------
// Page surface

namespace lhsync {
namespace overlay {

namespace {

// Pixels of a target as R G B A with straight alpha.
void TargetRgba(const ui::SoftTarget &t, std::vector<uint8_t> &rgba) {
  const uint8_t *d = t.Data();
  std::vector<uint8_t> bgra(d, d + (size_t)t.Width() * t.Height() * 4);
  BgraToRgba(bgra, rgba);
}

class SoftSurface : public PageSurface {
 public:
  explicit SoftSurface(std::unique_ptr<ui::SoftTarget> t) : target_(std::move(t)) {}

  bool Present(vr::VROverlayHandle_t overlay, const std::function<void(ui::Canvas &)> &draw) override {
    draw(target_->Begin(1.0f));
    if (!target_->End()) return false;
    TargetRgba(*target_, rgba_);
    vr::VROverlay()->SetOverlayRaw(overlay, rgba_.data(), (uint32_t)target_->Width(), (uint32_t)target_->Height(), 4);
    return true;
  }

 private:
  std::unique_ptr<ui::SoftTarget> target_;
  std::vector<uint8_t> rgba_;
};

}  // namespace

std::unique_ptr<PageSurface> CreatePageSurface(const TextureSize &ts) {
  std::unique_ptr<ui::SoftTarget> t = ui::CreateSoftTarget(ts.width, ts.height);
  if (!t) return nullptr;
  return std::make_unique<SoftSurface>(std::move(t));
}

bool ThumbnailRgba(std::vector<uint8_t> &rgba) {
  std::unique_ptr<ui::SoftTarget> t = ui::CreateSoftTarget(kThumbSize, kThumbSize);
  if (!t) return false;
  ui::Canvas &cv = t->Begin(1.0f);
  cv.Clear(ui::Rgb(0, 0));
  ui::DrawAppIcon(cv, 0, 0, (float)kThumbSize);
  t->End();
  TargetRgba(*t, rgba);
  return true;
}

}  // namespace overlay
}  // namespace lhsync
