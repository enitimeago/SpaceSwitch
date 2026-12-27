#include "hosts/monado/xr_api.h"

#include <dlfcn.h>

namespace lhsync {
namespace monado {

namespace {

#define LHSYNC_XR_INSTANCE_FNS(X)                                                                                \
  X(xrDestroyInstance) X(xrGetInstanceProperties) X(xrGetSystem) X(xrCreateSession) X(xrDestroySession)          \
  X(xrPollEvent) X(xrBeginSession) X(xrEndSession) X(xrCreateReferenceSpace) X(xrDestroySpace) X(xrLocateSpace)  \
  X(xrConvertTimespecTimeToTimeKHR) X(xrCreateXDevListMNDX) X(xrGetXDevListGenerationNumberMNDX)                 \
  X(xrEnumerateXDevsMNDX) X(xrGetXDevPropertiesMNDX) X(xrDestroyXDevListMNDX) X(xrCreateXDevSpaceMNDX)

class LoaderXrApi : public XrApi {
 public:
  LoaderXrApi(void *lib, PFN_xrGetInstanceProcAddr gipa) : lib_(lib), gipa_(gipa) {}
  // The loader stays loaded until the process ends.
  ~LoaderXrApi() override = default;

  XrResult CreateInstance(const XrInstanceCreateInfo *info, XrInstance *instance) override {
    PFN_xrCreateInstance create = nullptr;
    gipa_(XR_NULL_HANDLE, "xrCreateInstance", (PFN_xrVoidFunction *)&create);
    if (!create) return XR_ERROR_RUNTIME_UNAVAILABLE;
    XrResult r = create(info, instance);
    if (XR_FAILED(r)) return r;
    bool all = true;
#define X(n)                                                                  \
  n##_ = nullptr;                                                             \
  gipa_(*instance, #n, (PFN_xrVoidFunction *)&n##_);                          \
  all = all && n##_ != nullptr;
    LHSYNC_XR_INSTANCE_FNS(X)
#undef X
    if (!all) {
      PFN_xrDestroyInstance destroy = nullptr;
      gipa_(*instance, "xrDestroyInstance", (PFN_xrVoidFunction *)&destroy);
      if (destroy) destroy(*instance);
      *instance = XR_NULL_HANDLE;
      return XR_ERROR_FUNCTION_UNSUPPORTED;
    }
    return r;
  }
  XrResult DestroyInstance(XrInstance i) override { return xrDestroyInstance_(i); }
  XrResult GetInstanceProperties(XrInstance i, XrInstanceProperties *p) override {
    return xrGetInstanceProperties_(i, p);
  }
  XrResult GetSystem(XrInstance i, const XrSystemGetInfo *g, XrSystemId *s) override { return xrGetSystem_(i, g, s); }
  XrResult CreateSession(XrInstance i, const XrSessionCreateInfo *c, XrSession *s) override {
    return xrCreateSession_(i, c, s);
  }
  XrResult DestroySession(XrSession s) override { return xrDestroySession_(s); }
  XrResult PollEvent(XrInstance i, XrEventDataBuffer *e) override { return xrPollEvent_(i, e); }
  XrResult BeginSession(XrSession s, const XrSessionBeginInfo *b) override { return xrBeginSession_(s, b); }
  XrResult EndSession(XrSession s) override { return xrEndSession_(s); }
  XrResult CreateReferenceSpace(XrSession s, const XrReferenceSpaceCreateInfo *c, XrSpace *sp) override {
    return xrCreateReferenceSpace_(s, c, sp);
  }
  XrResult DestroySpace(XrSpace s) override { return xrDestroySpace_(s); }
  XrResult LocateSpace(XrSpace s, XrSpace b, XrTime t, XrSpaceLocation *l) override {
    return xrLocateSpace_(s, b, t, l);
  }
  XrResult ConvertTimespecTimeToTime(XrInstance i, const struct timespec *ts, XrTime *t) override {
    return xrConvertTimespecTimeToTimeKHR_(i, ts, t);
  }
  XrResult CreateXDevList(XrSession s, const XrCreateXDevListInfoMNDX *c, XrXDevListMNDX *l) override {
    return xrCreateXDevListMNDX_(s, c, l);
  }
  XrResult GetXDevListGenerationNumber(XrXDevListMNDX l, uint64_t *g) override {
    return xrGetXDevListGenerationNumberMNDX_(l, g);
  }
  XrResult EnumerateXDevs(XrXDevListMNDX l, uint32_t cap, uint32_t *n, XrXDevIdMNDX *ids) override {
    return xrEnumerateXDevsMNDX_(l, cap, n, ids);
  }
  XrResult GetXDevProperties(XrXDevListMNDX l, const XrGetXDevInfoMNDX *g, XrXDevPropertiesMNDX *p) override {
    return xrGetXDevPropertiesMNDX_(l, g, p);
  }
  XrResult DestroyXDevList(XrXDevListMNDX l) override { return xrDestroyXDevListMNDX_(l); }
  XrResult CreateXDevSpace(XrSession s, const XrCreateXDevSpaceInfoMNDX *c, XrSpace *sp) override {
    return xrCreateXDevSpaceMNDX_(s, c, sp);
  }

 private:
  void *lib_;
  PFN_xrGetInstanceProcAddr gipa_;
#define X(n) PFN_##n n##_ = nullptr;
  LHSYNC_XR_INSTANCE_FNS(X)
#undef X
};

}  // namespace

std::unique_ptr<XrApi> LoadXrApi(std::string *error) {
  void *lib = nullptr;
  for (const char *n : {"libopenxr_loader.so.1", "libopenxr_loader.so"})
    if ((lib = dlopen(n, RTLD_NOW | RTLD_LOCAL))) break;
  if (!lib) {
    if (error) *error = "no OpenXR loader (libopenxr_loader.so.1)";
    return nullptr;
  }
  auto gipa = (PFN_xrGetInstanceProcAddr)dlsym(lib, "xrGetInstanceProcAddr");
  if (!gipa) {
    if (error) *error = "the OpenXR loader has no xrGetInstanceProcAddr";
    dlclose(lib);
    return nullptr;
  }
  return std::unique_ptr<XrApi>(new LoaderXrApi(lib, gipa));
}

}  // namespace monado
}  // namespace lhsync
