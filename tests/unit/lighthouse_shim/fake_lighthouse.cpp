// Stands in for Valve's or openhouse's driver_lighthouse.so: one controller when it starts, another in its first frame.
#include <string.h>

#include "openvr_driver.h"

namespace {

void Write(vr::PropertyContainerHandle_t c, vr::ETrackedDeviceProperty p, const char *s, vr::IVRProperties *to) {
  vr::PropertyWrite_t w{};
  w.prop = p, w.writeType = vr::PropertyWrite_Set, w.unTag = vr::k_unStringPropertyTag;
  w.pvBuffer = (void *)s, w.unBufferSize = (uint32_t)strlen(s) + 1;
  to->WritePropertyBatch(c, &w, 1);
}

struct Device : vr::ITrackedDeviceServerDriver {
  const char *receiver;
  vr::IVRProperties *props = nullptr;
  explicit Device(const char *r) : receiver(r) {}
  vr::EVRInitError Activate(uint32_t i) override {
    Write(props->TrackedDeviceToPropertyContainer(i), vr::Prop_ConnectedWirelessDongle_String, receiver, props);
    return vr::VRInitError_None;
  }
  void Deactivate() override {}
  void EnterStandby() override {}
  void *GetComponent(const char *) override { return nullptr; }
  void DebugRequest(const char *, char *, uint32_t) override {}
  vr::DriverPose_t GetPose() override { return {}; }
};

struct Provider : vr::IServerTrackedDeviceProvider {
  Device a{"RX-1"}, b{"RX-2"};
  vr::IVRServerDriverHost *host = nullptr;
  bool second = false;
  vr::EVRInitError Init(vr::IVRDriverContext *c) override {
    vr::EVRInitError e;
    a.props = b.props = (vr::IVRProperties *)c->GetGenericInterface(vr::IVRProperties_Version, &e);
    host = (vr::IVRServerDriverHost *)c->GetGenericInterface(vr::IVRServerDriverHost_Version, &e);
    if (c->GetGenericInterface("IVRNothing_001", &e) || c->GetDriverHandle() != 42) return vr::VRInitError_Driver_Failed;
    return host->TrackedDeviceAdded("LHR-00000001", vr::TrackedDeviceClass_Controller, &a) ? vr::VRInitError_None
                                                                                          : vr::VRInitError_Driver_Failed;
  }
  void Cleanup() override {}
  const char *const *GetInterfaceVersions() override { return vr::k_InterfaceVersions; }
  void RunFrame() override {
    if (!second) host->TrackedDeviceAdded("LHR-00000002", vr::TrackedDeviceClass_GenericTracker, &b);
    second = true;
  }
  bool ShouldBlockStandbyMode() override { return true; }
  void EnterStandby() override {}
  void LeaveStandby() override {}
} provider;

}  // namespace

extern "C" __attribute__((visibility("default"))) void *HmdDriverFactory(const char *name, int *e) {
  if (!strcmp(name, vr::IServerTrackedDeviceProvider_Version)) return &provider;
  if (e) *e = vr::VRInitError_Init_InterfaceNotFound;
  return nullptr;
}
