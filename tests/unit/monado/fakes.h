// Fakes of the OpenXR runtime and libmonado for the Monado host tests.
#pragma once
#include <functional>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "core/util/event.h"
#include "hosts/monado/monado_api.h"
#include "hosts/monado/monado_host.h"
#include "hosts/monado/xr_api.h"

namespace lhsync {
namespace monado_test {

using monado::Rigid;

struct FakeXDev {
  uint64_t id = 0;
  std::string name, serial;
  bool can_space = true;
  Rigid pose;  // in STAGE
  bool tracked = true;
};

struct FakeMndDevice {
  std::string name, serial;
  uint32_t origin = 0;
};

struct FakeOrigin {
  std::string name;
  Rigid offset;
};

struct FakeRuntime {
  std::mutex m;

  // OpenXR.
  XrResult create_result = XR_SUCCESS;
  bool create_blocks = false;     // CreateInstance waits until Release()
  bool create_inside = false;     // CreateInstance is waiting
  std::function<void()> on_create;  // called in CreateInstance
  std::condition_variable cv;
  int create_calls = 0;
  int instances = 0;  // instances alive
  int sessions = 0;   // sessions alive
  std::string runtime_name = "Fake Runtime";
  std::deque<XrSessionState> states;  // session state events queued
  bool instance_loss = false;         // the next PollEvent reports XR_TYPE_EVENT_DATA_INSTANCE_LOSS_PENDING
  std::vector<FakeXDev> xdevs;
  uint64_t generation = 1;
  int lists_created = 0;
  XrTime last_locate_time = 0;
  std::function<void()> before_locate;  // called by every LocateSpace, with m held
  int64_t xr_time_offset_ns = 5000;  // XrTime = CLOCK_MONOTONIC ns + this

  // libmonado.
  bool connect_ok = true;
  bool connected = false;
  int connects = 0;
  bool ended = false;  // the runtime the connection was made to has ended: lists stay, calls fail until Connect
  std::vector<FakeMndDevice> mnd_devices;
  int32_t head = -1;
  std::vector<FakeOrigin> origins;
  Rigid stage;
  bool set_fails = false;
  std::vector<std::pair<uint32_t, Rigid>> sets;  // every SetTrackingOriginOffset

  void Release() {
    std::lock_guard<std::mutex> g(m);
    create_blocks = false;
    cv.notify_all();
  }
};

inline XrSpace SpaceOf(uint64_t id) { return (XrSpace)(uintptr_t)(0x1000 + id); }
inline const XrSpace kStageSpace = (XrSpace)(uintptr_t)0x20;

inline mnd_pose_t Mnd(const Rigid &r) { return monado::ToMnd(r); }

class FakeXrApi : public monado::XrApi {
 public:
  explicit FakeXrApi(std::shared_ptr<FakeRuntime> rt) : rt_(std::move(rt)) {}

  XrResult CreateInstance(const XrInstanceCreateInfo *info, XrInstance *instance) override {
    std::unique_lock<std::mutex> g(rt_->m);
    rt_->create_calls++;
    if (rt_->on_create) rt_->on_create();
    bool headless = false, xdev = false, timespec = false;
    for (uint32_t i = 0; i < info->enabledExtensionCount; i++) {
      std::string e = info->enabledExtensionNames[i];
      headless = headless || e == XR_MND_HEADLESS_EXTENSION_NAME;
      xdev = xdev || e == XR_MNDX_XDEV_SPACE_EXTENSION_NAME;
      timespec = timespec || e == XR_KHR_CONVERT_TIMESPEC_TIME_EXTENSION_NAME;
    }
    if (!headless || !xdev || !timespec) return XR_ERROR_EXTENSION_NOT_PRESENT;
    rt_->create_inside = true;
    rt_->cv.wait(g, [&] { return !rt_->create_blocks; });
    rt_->create_inside = false;
    if (XR_FAILED(rt_->create_result)) return rt_->create_result;
    rt_->instances++;
    *instance = (XrInstance)(uintptr_t)1;
    return XR_SUCCESS;
  }
  XrResult DestroyInstance(XrInstance) override {
    std::lock_guard<std::mutex> g(rt_->m);
    rt_->instances--;
    return XR_SUCCESS;
  }
  XrResult GetInstanceProperties(XrInstance, XrInstanceProperties *p) override {
    std::lock_guard<std::mutex> g(rt_->m);
    std::strncpy(p->runtimeName, rt_->runtime_name.c_str(), XR_MAX_RUNTIME_NAME_SIZE - 1);
    return XR_SUCCESS;
  }
  XrResult GetSystem(XrInstance, const XrSystemGetInfo *, XrSystemId *s) override {
    *s = 7;
    return XR_SUCCESS;
  }
  XrResult CreateSession(XrInstance, const XrSessionCreateInfo *info, XrSession *s) override {
    if (info->next != nullptr) return XR_ERROR_VALIDATION_FAILURE;  // headless: no graphics binding
    std::lock_guard<std::mutex> g(rt_->m);
    rt_->sessions++;
    *s = (XrSession)(uintptr_t)2;
    return XR_SUCCESS;
  }
  XrResult DestroySession(XrSession) override {
    std::lock_guard<std::mutex> g(rt_->m);
    rt_->sessions--;
    return XR_SUCCESS;
  }
  XrResult PollEvent(XrInstance, XrEventDataBuffer *e) override {
    std::lock_guard<std::mutex> g(rt_->m);
    if (rt_->instance_loss) {
      rt_->instance_loss = false;
      e->type = XR_TYPE_EVENT_DATA_INSTANCE_LOSS_PENDING;
      return XR_SUCCESS;
    }
    if (rt_->states.empty()) return XR_EVENT_UNAVAILABLE;
    auto *s = reinterpret_cast<XrEventDataSessionStateChanged *>(e);
    s->type = XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED;
    s->state = rt_->states.front();
    rt_->states.pop_front();
    return XR_SUCCESS;
  }
  XrResult BeginSession(XrSession, const XrSessionBeginInfo *) override { return XR_SUCCESS; }
  XrResult EndSession(XrSession) override { return XR_SUCCESS; }
  XrResult CreateReferenceSpace(XrSession, const XrReferenceSpaceCreateInfo *info, XrSpace *sp) override {
    if (info->referenceSpaceType != XR_REFERENCE_SPACE_TYPE_STAGE) return XR_ERROR_VALIDATION_FAILURE;
    *sp = kStageSpace;
    return XR_SUCCESS;
  }
  XrResult DestroySpace(XrSpace) override { return XR_SUCCESS; }
  XrResult LocateSpace(XrSpace space, XrSpace base, XrTime t, XrSpaceLocation *l) override {
    std::lock_guard<std::mutex> g(rt_->m);
    if (rt_->before_locate) rt_->before_locate();
    rt_->last_locate_time = t;
    l->locationFlags = 0;
    if (base != kStageSpace) return XR_ERROR_HANDLE_INVALID;
    for (const FakeXDev &d : rt_->xdevs) {
      if (SpaceOf(d.id) != space) continue;
      if (d.tracked)
        l->locationFlags = XR_SPACE_LOCATION_POSITION_VALID_BIT | XR_SPACE_LOCATION_ORIENTATION_VALID_BIT |
                           XR_SPACE_LOCATION_POSITION_TRACKED_BIT | XR_SPACE_LOCATION_ORIENTATION_TRACKED_BIT;
      l->pose.orientation = XrQuaternionf{(float)d.pose.q.x, (float)d.pose.q.y, (float)d.pose.q.z, (float)d.pose.q.w};
      l->pose.position = XrVector3f{(float)d.pose.p.x, (float)d.pose.p.y, (float)d.pose.p.z};
      return XR_SUCCESS;
    }
    return XR_ERROR_HANDLE_INVALID;
  }
  XrResult ConvertTimespecTimeToTime(XrInstance, const struct timespec *ts, XrTime *t) override {
    std::lock_guard<std::mutex> g(rt_->m);
    *t = (XrTime)ts->tv_sec * 1000000000 + ts->tv_nsec + rt_->xr_time_offset_ns;
    return XR_SUCCESS;
  }
  XrResult CreateXDevList(XrSession, const XrCreateXDevListInfoMNDX *, XrXDevListMNDX *l) override {
    std::lock_guard<std::mutex> g(rt_->m);
    rt_->lists_created++;
    *l = (XrXDevListMNDX)(uintptr_t)3;
    return XR_SUCCESS;
  }
  XrResult GetXDevListGenerationNumber(XrXDevListMNDX, uint64_t *gen) override {
    std::lock_guard<std::mutex> g(rt_->m);
    *gen = rt_->generation;
    return XR_SUCCESS;
  }
  XrResult EnumerateXDevs(XrXDevListMNDX, uint32_t cap, uint32_t *n, XrXDevIdMNDX *ids) override {
    std::lock_guard<std::mutex> g(rt_->m);
    *n = (uint32_t)rt_->xdevs.size();
    if (cap == 0) return XR_SUCCESS;
    if (cap < *n) return XR_ERROR_SIZE_INSUFFICIENT;
    for (size_t i = 0; i < rt_->xdevs.size(); i++) ids[i] = rt_->xdevs[i].id;
    return XR_SUCCESS;
  }
  XrResult GetXDevProperties(XrXDevListMNDX, const XrGetXDevInfoMNDX *info, XrXDevPropertiesMNDX *p) override {
    std::lock_guard<std::mutex> g(rt_->m);
    for (const FakeXDev &d : rt_->xdevs) {
      if (d.id != info->id) continue;
      std::strncpy(p->name, d.name.c_str(), sizeof p->name - 1);
      std::strncpy(p->serial, d.serial.c_str(), sizeof p->serial - 1);
      p->canCreateSpace = d.can_space ? XR_TRUE : XR_FALSE;
      return XR_SUCCESS;
    }
    return XR_ERROR_HANDLE_INVALID;
  }
  XrResult DestroyXDevList(XrXDevListMNDX) override { return XR_SUCCESS; }
  XrResult CreateXDevSpace(XrSession, const XrCreateXDevSpaceInfoMNDX *info, XrSpace *sp) override {
    *sp = SpaceOf(info->id);
    return XR_SUCCESS;
  }

 private:
  std::shared_ptr<FakeRuntime> rt_;
};

class FakeMonadoApi : public monado::MonadoApi {
 public:
  explicit FakeMonadoApi(std::shared_ptr<FakeRuntime> rt) : rt_(std::move(rt)) {}

  bool Connect() override {
    std::lock_guard<std::mutex> g(rt_->m);
    rt_->connects++;
    rt_->connected = rt_->connect_ok;
    if (rt_->connected) rt_->ended = false;
    return rt_->connected;
  }
  void Disconnect() override {
    std::lock_guard<std::mutex> g(rt_->m);
    rt_->connected = false;
  }
  bool Alive() override {
    std::lock_guard<std::mutex> g(rt_->m);
    return rt_->connected && !rt_->ended;
  }
  mnd_result_t DeviceCount(uint32_t *n) override {
    std::lock_guard<std::mutex> g(rt_->m);
    *n = (uint32_t)rt_->mnd_devices.size();
    return MND_SUCCESS;
  }
  mnd_result_t DeviceInfo(uint32_t i, uint32_t *id, const char **name) override {
    std::lock_guard<std::mutex> g(rt_->m);
    if (i >= rt_->mnd_devices.size()) return MND_ERROR_INVALID_VALUE;
    *id = i;
    names_.push_back(rt_->mnd_devices[i].name);
    *name = names_.back().c_str();
    return MND_SUCCESS;
  }
  mnd_result_t DeviceString(uint32_t i, mnd_property_t p, const char **v) override {
    std::lock_guard<std::mutex> g(rt_->m);
    if (i >= rt_->mnd_devices.size() || p != MND_PROPERTY_SERIAL_STRING) return MND_ERROR_INVALID_PROPERTY;
    names_.push_back(rt_->mnd_devices[i].serial);
    *v = names_.back().c_str();
    return MND_SUCCESS;
  }
  mnd_result_t DeviceU32(uint32_t i, mnd_property_t p, uint32_t *v) override {
    std::lock_guard<std::mutex> g(rt_->m);
    if (i >= rt_->mnd_devices.size() || p != MND_PROPERTY_TRACKING_ORIGIN_U32) return MND_ERROR_INVALID_PROPERTY;
    *v = rt_->mnd_devices[i].origin;
    return MND_SUCCESS;
  }
  mnd_result_t DeviceFromRole(const char *role, int32_t *index) override {
    std::lock_guard<std::mutex> g(rt_->m);
    if (std::string(role) != "head") return MND_ERROR_INVALID_VALUE;
    *index = rt_->head;
    return MND_SUCCESS;
  }
  mnd_result_t ReferenceSpaceOffset(mnd_reference_space_type_t t, mnd_pose_t *o) override {
    std::lock_guard<std::mutex> g(rt_->m);
    if (rt_->ended) return MND_ERROR_OPERATION_FAILED;
    if (t != MND_SPACE_REFERENCE_TYPE_STAGE) return MND_ERROR_INVALID_VALUE;
    *o = Mnd(rt_->stage);
    return MND_SUCCESS;
  }
  mnd_result_t TrackingOriginCount(uint32_t *n) override {
    std::lock_guard<std::mutex> g(rt_->m);
    *n = (uint32_t)rt_->origins.size();
    return MND_SUCCESS;
  }
  mnd_result_t TrackingOriginName(uint32_t o, const char **n) override {
    std::lock_guard<std::mutex> g(rt_->m);
    if (o >= rt_->origins.size()) return MND_ERROR_INVALID_VALUE;
    names_.push_back(rt_->origins[o].name);
    *n = names_.back().c_str();
    return MND_SUCCESS;
  }
  mnd_result_t TrackingOriginOffset(uint32_t o, mnd_pose_t *p) override {
    std::lock_guard<std::mutex> g(rt_->m);
    if (rt_->ended) return MND_ERROR_OPERATION_FAILED;
    if (o >= rt_->origins.size()) return MND_ERROR_INVALID_VALUE;
    *p = Mnd(rt_->origins[o].offset);
    return MND_SUCCESS;
  }
  mnd_result_t SetTrackingOriginOffset(uint32_t o, const mnd_pose_t *p) override {
    std::lock_guard<std::mutex> g(rt_->m);
    if (o >= rt_->origins.size() || rt_->set_fails || rt_->ended) return MND_ERROR_OPERATION_FAILED;
    rt_->origins[o].offset = monado::FromMnd(*p);
    rt_->sets.push_back({o, monado::FromMnd(*p)});
    return MND_SUCCESS;
  }

 private:
  std::shared_ptr<FakeRuntime> rt_;
  std::deque<std::string> names_;  // strings handed out stay valid for the object's life
};

// Events kept in memory.
class EventLog : public EventSink {
 public:
  void OnEvent(const Event &e) override {
    std::lock_guard<std::mutex> g(m_);
    texts_.push_back(FormatEvent(e));
  }
  int Count(const std::string &code) const {
    std::lock_guard<std::mutex> g(m_);
    int n = 0;
    for (const std::string &t : texts_)
      if (t == code || t.rfind(code + " ", 0) == 0) n++;
    return n;
  }
  std::vector<std::string> texts() const {
    std::lock_guard<std::mutex> g(m_);
    return texts_;
  }

 private:
  mutable std::mutex m_;
  std::vector<std::string> texts_;
};

// A sink that keeps the poses it gets.
class PoseLog : public HostPoseSink {
 public:
  struct Pose {
    int device = -1;  // -1: head
    double t = 0;
    Quat q;
    V3 p;
  };
  void OnHeadPose(double t, const Quat &q, V3 p) override {
    std::lock_guard<std::mutex> g(m_);
    poses_.push_back(Pose{-1, t, q, p});
  }
  void OnDevicePose(int device, double t, V3 p, const Quat &q) override {
    std::lock_guard<std::mutex> g(m_);
    poses_.push_back(Pose{device, t, q, p});
  }
  std::vector<Pose> poses() const {
    std::lock_guard<std::mutex> g(m_);
    return poses_;
  }
  void Clear() {
    std::lock_guard<std::mutex> g(m_);
    poses_.clear();
  }

 private:
  mutable std::mutex m_;
  std::vector<Pose> poses_;
};

// Options of a MonadoHost on a fake runtime. open_on_first_call false: the test drives Step.
inline monado::MonadoHostOptions FakeOptions(std::shared_ptr<FakeRuntime> rt, EventSink *events,
                                             bool open_on_first_call = false) {
  monado::MonadoHostOptions o;
  o.open_xr = [rt](std::string *) { return std::unique_ptr<monado::XrApi>(new FakeXrApi(rt)); };
  o.open_monado = [rt](std::string *) { return std::unique_ptr<monado::MonadoApi>(new FakeMonadoApi(rt)); };
  o.runtime_texts = [] { return std::vector<std::string>{"/usr/share/openxr/1/openxr_wivrn.json"}; };
  o.events = events;
  o.open_on_first_call = open_on_first_call;
  return o;
}

// A runtime with an HMD on origin 0 ("Headset origin") and two lighthouse controllers on origin 1 ("Lighthouse
// origin"); the session state READY is queued.
inline std::shared_ptr<FakeRuntime> StandardRuntime() {
  auto rt = std::make_shared<FakeRuntime>();
  rt->origins = {FakeOrigin{"Headset origin", Rigid()}, FakeOrigin{"Lighthouse origin", Rigid()}};
  rt->mnd_devices = {FakeMndDevice{"Streamed HMD", "HMD-0001", 0}, FakeMndDevice{"Controller", "LHR-00000001", 1},
                     FakeMndDevice{"Tracker", "LHR-00000002", 1}};
  rt->head = 0;
  FakeXDev hmd{11, "Streamed HMD", "HMD-0001", true, Rigid(), true};
  FakeXDev c1{12, "Controller", "LHR-00000001", true, Rigid(), true};
  FakeXDev c2{13, "Tracker", "LHR-00000002", true, Rigid(), true};
  rt->xdevs = {hmd, c1, c2};
  rt->states = {XR_SESSION_STATE_READY};
  return rt;
}

}  // namespace monado_test
}  // namespace lhsync
