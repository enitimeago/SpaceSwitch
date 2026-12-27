#include "hosts/monado/openxr_session.h"

#include <cmath>
#include <cstring>

namespace lhsync {
namespace monado {

namespace {

// An OpenXR structure with every member zero and its type set.
template <class T>
T XrStruct(XrStructureType type) {
  T s{};
  s.type = type;
  return s;
}

}  // namespace

XrResult OpenXrSession::Open(std::string *step) {
  Close();
  const char *exts[] = {XR_MND_HEADLESS_EXTENSION_NAME, XR_KHR_CONVERT_TIMESPEC_TIME_EXTENSION_NAME,
                        XR_MNDX_XDEV_SPACE_EXTENSION_NAME};
  auto ci = XrStruct<XrInstanceCreateInfo>(XR_TYPE_INSTANCE_CREATE_INFO);
  std::strncpy(ci.applicationInfo.applicationName, "LHSync", XR_MAX_APPLICATION_NAME_SIZE - 1);
  std::strncpy(ci.applicationInfo.engineName, "LHSync", XR_MAX_ENGINE_NAME_SIZE - 1);
  ci.applicationInfo.applicationVersion = 2;
  ci.applicationInfo.apiVersion = XR_MAKE_VERSION(1, 0, 0);
  ci.enabledExtensionCount = 3;
  ci.enabledExtensionNames = exts;
  auto fail = [&](XrResult r, const char *what) {
    if (step) *step = what;
    Close();
    return r;
  };
  XrInstance inst = XR_NULL_HANDLE;
  XrResult r = api_.CreateInstance(&ci, &inst);
  if (XR_FAILED(r)) return fail(r, "xrCreateInstance");
  instance_ = inst;
  auto props = XrStruct<XrInstanceProperties>(XR_TYPE_INSTANCE_PROPERTIES);
  if (XR_SUCCEEDED(api_.GetInstanceProperties(instance_, &props))) {
    props.runtimeName[XR_MAX_RUNTIME_NAME_SIZE - 1] = 0;
    runtime_name_ = props.runtimeName;
  }
  auto gi = XrStruct<XrSystemGetInfo>(XR_TYPE_SYSTEM_GET_INFO);
  gi.formFactor = XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY;
  r = api_.GetSystem(instance_, &gi, &system_);
  if (XR_FAILED(r)) return fail(r, "xrGetSystem");
  auto sc = XrStruct<XrSessionCreateInfo>(XR_TYPE_SESSION_CREATE_INFO);
  sc.systemId = system_;
  r = api_.CreateSession(instance_, &sc, &session_);
  if (XR_FAILED(r)) {
    session_ = XR_NULL_HANDLE;
    return fail(r, "xrCreateSession");
  }
  auto rs = XrStruct<XrReferenceSpaceCreateInfo>(XR_TYPE_REFERENCE_SPACE_CREATE_INFO);
  rs.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_STAGE;
  rs.poseInReferenceSpace.orientation.w = 1;
  r = api_.CreateReferenceSpace(session_, &rs, &stage_);
  if (XR_FAILED(r)) {
    stage_ = XR_NULL_HANDLE;
    return fail(r, "xrCreateReferenceSpace");
  }
  if (step) step->clear();
  return XR_SUCCESS;
}

void OpenXrSession::DropDevices() {
  for (XrDevice &d : devices_)
    if (d.space != XR_NULL_HANDLE) api_.DestroySpace(d.space);
  devices_.clear();
  if (list_ != XR_NULL_HANDLE) api_.DestroyXDevList(list_);
  list_ = XR_NULL_HANDLE;
  generation_ = 0;
}

void OpenXrSession::Close() {
  DropDevices();
  if (stage_ != XR_NULL_HANDLE) api_.DestroySpace(stage_);
  if (session_ != XR_NULL_HANDLE) api_.DestroySession(session_);
  if (instance_ != XR_NULL_HANDLE) api_.DestroyInstance(instance_);
  stage_ = XR_NULL_HANDLE;
  session_ = XR_NULL_HANDLE;
  instance_ = XR_NULL_HANDLE;
  system_ = XR_NULL_SYSTEM_ID;
  running_ = false;
  runtime_name_.clear();
}

bool OpenXrSession::Pump() {
  if (instance_ == XR_NULL_HANDLE || session_ == XR_NULL_HANDLE) return false;
  for (int i = 0; i < 64; i++) {
    auto ev = XrStruct<XrEventDataBuffer>(XR_TYPE_EVENT_DATA_BUFFER);
    XrResult r = api_.PollEvent(instance_, &ev);
    if (r == XR_EVENT_UNAVAILABLE) return true;
    if (XR_FAILED(r)) return false;
    if (ev.type == XR_TYPE_EVENT_DATA_INSTANCE_LOSS_PENDING) return false;
    if (ev.type != XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED) continue;
    const auto *s = reinterpret_cast<const XrEventDataSessionStateChanged *>(&ev);
    if (s->state == XR_SESSION_STATE_READY && !running_) {
      auto bi = XrStruct<XrSessionBeginInfo>(XR_TYPE_SESSION_BEGIN_INFO);
      bi.primaryViewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
      if (XR_SUCCEEDED(api_.BeginSession(session_, &bi))) running_ = true;
    } else if (s->state == XR_SESSION_STATE_STOPPING && running_) {
      api_.EndSession(session_);
      running_ = false;
    } else if (s->state == XR_SESSION_STATE_EXITING || s->state == XR_SESSION_STATE_LOSS_PENDING) {
      return false;
    }
  }
  return true;
}

bool OpenXrSession::Devices(std::vector<XrDevice> *out, bool *changed) {
  *changed = false;
  if (session_ == XR_NULL_HANDLE) return false;
  if (list_ != XR_NULL_HANDLE) {
    uint64_t g = 0;
    if (XR_SUCCEEDED(api_.GetXDevListGenerationNumber(list_, &g)) && g == generation_) {
      *out = devices_;
      return true;
    }
  }
  DropDevices();
  *changed = true;
  auto li = XrStruct<XrCreateXDevListInfoMNDX>(XR_TYPE_CREATE_XDEV_LIST_INFO_MNDX);
  if (XR_FAILED(api_.CreateXDevList(session_, &li, &list_))) {
    list_ = XR_NULL_HANDLE;
    out->clear();
    return false;
  }
  api_.GetXDevListGenerationNumber(list_, &generation_);
  uint32_t n = 0;
  std::vector<XrXDevIdMNDX> ids;
  if (XR_SUCCEEDED(api_.EnumerateXDevs(list_, 0, &n, nullptr)) && n > 0) {
    ids.resize(n);
    if (XR_FAILED(api_.EnumerateXDevs(list_, n, &n, ids.data()))) n = 0;
    ids.resize(n);
  }
  for (XrXDevIdMNDX id : ids) {
    auto gi = XrStruct<XrGetXDevInfoMNDX>(XR_TYPE_GET_XDEV_INFO_MNDX);
    gi.id = id;
    auto pr = XrStruct<XrXDevPropertiesMNDX>(XR_TYPE_XDEV_PROPERTIES_MNDX);
    if (XR_FAILED(api_.GetXDevProperties(list_, &gi, &pr)) || !pr.canCreateSpace) continue;
    pr.name[sizeof pr.name - 1] = 0;
    pr.serial[sizeof pr.serial - 1] = 0;
    XrDevice d;
    d.id = id;
    d.name = pr.name;
    d.serial = pr.serial;
    auto si = XrStruct<XrCreateXDevSpaceInfoMNDX>(XR_TYPE_CREATE_XDEV_SPACE_INFO_MNDX);
    si.xdevList = list_;
    si.id = id;
    si.offset.orientation.w = 1;
    if (XR_FAILED(api_.CreateXDevSpace(session_, &si, &d.space))) continue;
    devices_.push_back(d);
  }
  *out = devices_;
  return true;
}

bool OpenXrSession::Locate(XrSpace space, XrTime t, Rigid *out) {
  if (stage_ == XR_NULL_HANDLE || space == XR_NULL_HANDLE) return false;
  auto loc = XrStruct<XrSpaceLocation>(XR_TYPE_SPACE_LOCATION);
  if (XR_FAILED(api_.LocateSpace(space, stage_, t, &loc))) return false;
  const XrSpaceLocationFlags need = XR_SPACE_LOCATION_POSITION_VALID_BIT | XR_SPACE_LOCATION_ORIENTATION_VALID_BIT |
                                    XR_SPACE_LOCATION_POSITION_TRACKED_BIT |
                                    XR_SPACE_LOCATION_ORIENTATION_TRACKED_BIT;
  if ((loc.locationFlags & need) != need) return false;
  out->q = Quat{loc.pose.orientation.w, loc.pose.orientation.x, loc.pose.orientation.y, loc.pose.orientation.z};
  out->p = V3{loc.pose.position.x, loc.pose.position.y, loc.pose.position.z};
  return Finite(*out);
}

XrTime OpenXrSession::TimeAt(double monotonic_s) {
  if (instance_ == XR_NULL_HANDLE) return 0;
  struct timespec ts;
  double sec = std::floor(monotonic_s);
  ts.tv_sec = (time_t)sec;
  ts.tv_nsec = (long)((monotonic_s - sec) * 1e9);
  if (ts.tv_nsec >= 1000000000L) ts.tv_nsec = 999999999L;
  XrTime t = 0;
  if (XR_FAILED(api_.ConvertTimespecTimeToTime(instance_, &ts, &t))) return 0;
  return t;
}

}  // namespace monado
}  // namespace lhsync
