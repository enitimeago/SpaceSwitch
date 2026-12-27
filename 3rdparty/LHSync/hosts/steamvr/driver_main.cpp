// driver_lhsync: HmdDriverFactory and the IServerTrackedDeviceProvider of the SteamVR host.
#include <atomic>
#include <cstring>
#include <memory>
#include <string>

#include "core/util/event.h"
#include "hosts/steamvr/devices.h"
#include "hosts/steamvr/local_sources.h"
#include "hosts/steamvr/steamvr_host.h"
#include "service/service.h"
#include "hosts/steamvr/openvr_sdk.h"

#ifdef _WIN32
#define LHSYNC_DRIVER_EXPORT extern "C" __declspec(dllexport)
#else
#define LHSYNC_DRIVER_EXPORT extern "C" __attribute__((visibility("default")))
#endif

namespace lhsync {
namespace {

// Host events to vrserver's log, as "lhsync: <event text>", and to the service's event sink once it is set.
class DriverLog : public EventSink {
 public:
  void OnEvent(const Event &e) override {
    if (auto *log = vr::VRDriverLog()) log->Log(("lhsync: " + FormatEvent(e)).c_str());
    if (EventSink *next = next_.load(std::memory_order_acquire)) next->OnEvent(e);
  }
  void SetNext(EventSink *next) { next_.store(next, std::memory_order_release); }

 private:
  std::atomic<EventSink *> next_{nullptr};
};

class Provider : public vr::IServerTrackedDeviceProvider {
 public:
  vr::EVRInitError Init(vr::IVRDriverContext *ctx) override {
    VR_INIT_SERVER_DRIVER_CONTEXT(ctx);
    if (!host_) {
      devices_ = std::make_unique<Devices>(props_);
      host_ = std::make_unique<SteamVrHost>(*devices_, runtime_, &log_);
    }
    LocalSources local = MakeLocalSources();
    if (!head_) head_ = std::move(local.head);
    host_->Init();
    service_ = std::make_unique<Service>(*host_, ServiceOptions());
    log_.SetNext(service_->events());
    for (auto &s : local.stations) service_->AddStationSource(std::move(s));
    for (auto &p : local.imu) service_->AddImuProvider(std::move(p));
    service_->SetHeadSampleSource(head_.get());
    std::string error;
    if (!service_->Start(&error)) log_.OnEvent(Event{runtime_.Now(), "steamvr.service_failed", {FStr("error", error)}});
    return vr::VRInitError_None;
  }

  void Cleanup() override {
    if (service_) service_->Stop();
    if (host_) host_->Stop();
    log_.SetNext(nullptr);
    service_.reset();
    VR_CLEANUP_SERVER_DRIVER_CONTEXT();
  }

  const char *const *GetInterfaceVersions() override { return vr::k_InterfaceVersions; }

  void RunFrame() override {
    if (devices_) devices_->Frame();
  }

  bool ShouldBlockStandbyMode() override { return false; }
  void EnterStandby() override {}
  void LeaveStandby() override {}

 private:
  OpenVrDeviceProps props_;
  OpenVrRuntime runtime_;
  DriverLog log_;
  // Devices, host and head source stay until the process ends; vrserver's pose threads can call the tap's detour after
  // Cleanup.
  std::unique_ptr<Devices> devices_;
  std::unique_ptr<SteamVrHost> host_;
  std::unique_ptr<HeadSampleSource> head_;
  std::unique_ptr<Service> service_;
};

Provider g_provider;

}  // namespace
}  // namespace lhsync

LHSYNC_DRIVER_EXPORT void *HmdDriverFactory(const char *interface_name, int *return_code) {
  if (interface_name && std::strcmp(interface_name, vr::IServerTrackedDeviceProvider_Version) == 0)
    return &lhsync::g_provider;
  if (return_code) *return_code = vr::VRInitError_Init_InterfaceNotFound;
  return nullptr;
}
