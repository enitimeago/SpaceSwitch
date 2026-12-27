// MonadoHost: the Host under Monado and WiVRn.
#pragma once
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "core/util/event.h"
#include "hosts/monado/monado_api.h"
#include "hosts/monado/rigid.h"
#include "hosts/monado/xr_api.h"
#include "service/host.h"

namespace lhsync {
namespace monado {

struct MonadoHostOptions {
  // Open the runtime libraries. nullptr result: *error holds the reason; tried again 3 s later.
  std::function<std::unique_ptr<XrApi>(std::string *error)> open_xr;
  std::function<std::unique_ptr<MonadoApi>(std::string *error)> open_monado;
  // Texts the streamer id is taken from, besides the OpenXR runtime name (StreamerId): manifest path, runtime name and
  // libmonado path.
  std::function<std::vector<std::string>()> runtime_texts;
  std::string lighthousedb_path;  // "": no base stations
  std::string driver_receivers;   // the receivers of the devices, as LHSync's base station driver notes them; "": none
  int openhouse_port = 0;         // openhouse's telemetry: the receivers of its devices; 0: none
  std::string app_path;           // the app started by StartApp
  bool start_app = true;          // false: StartApp does nothing (whoever runs this opens the app)
  std::function<bool()> has_display;  // a graphical session exists; empty: none
  std::function<double()> clock;      // s, service clock; empty: platform::MonotonicSeconds
  EventSink *events = nullptr;        // host events; called on the runtime thread and the callers' threads
  bool open_on_first_call = true;     // the runtime thread starts at the first Hmd, Devices or Start call
};

// The options of lhsync-monado: the OpenXR loader, libmonado from the active runtime manifest, lighthousedb.json in
// SteamVR's config folder, the app "lhsync" next to the executable, $DISPLAY or $WAYLAND_DISPLAY.
MonadoHostOptions DefaultMonadoHostOptions(EventSink *events);

// Where an xdev space is on the device of this name: an Index controller's is at its grip.
Rigid IndexGrip(const std::string &name);
// mnd_pose_t <-> Rigid.
Rigid FromMnd(const mnd_pose_t &p);
mnd_pose_t ToMnd(const Rigid &r);

class MonadoHost : public Host {
 public:
  static constexpr double kRetryS = 3;            // s between runtime connection attempts
  static constexpr double kPollS = 0.004;         // s between pose polls while the session runs
  // WiVRn keeps a session without its headset while a program has it open, and this would be one. Its headset then
  // stays where it was, to the last digit: after kStillS this closes its OpenXR session, and looks for kLookS every
  // kAwayS whether the headset is back. The offsets stay.
  static constexpr double kStillS = 15;
  static constexpr double kLookS = 1.5;
  static constexpr double kAwayS = 4;
  static constexpr double kDevicesEveryS = 1;     // s between device list reads
  static constexpr double kOffsetsEveryS = 0.25;  // s between offset reads
  static constexpr double kWriteMoveM = 0.0002;   // 0.2 mm: a transform that moved more is written
  static constexpr double kWriteTurnDeg = 0.01;
  static constexpr double kChangedMoveM = 0.0005;  // 0.5 mm: an offset that moved more was changed by another program
  static constexpr double kChangedTurnDeg = 0.05;
  static constexpr double kChangedEventEveryS = 5;  // s, at most one origin_offset_changed event per origin

  explicit MonadoHost(MonadoHostOptions options);
  ~MonadoHost() override;  // Close()
  MonadoHost(const MonadoHost &) = delete;
  MonadoHost &operator=(const MonadoHost &) = delete;

  // Starts the runtime thread. Called by the first Hmd, Devices or Start call when open_on_first_call is set.
  void Open();
  // Ends the runtime thread and restores the offsets written.
  void Close();
  // true while the runtime thread is inside xrCreateInstance.
  bool blocked() const;
  // true while the runtime is there.
  bool connected() const;

  // One step of the runtime thread at time now (s): connection attempt, events, device list, offsets, poses.
  void Step(double now);

  // Host
  const char *name() const override { return "monado"; }
  const char *title() const override { return "Monado"; }
  HmdInfo Hmd() override;
  std::vector<HostDevice> Devices() override;
  bool Start(HostPoseSink *sink, std::string *error) override;
  void Stop() override;
  bool Stations(StationSnapshot &out) override;
  void Complete(StationSnapshot &s) override;
  void Apply(const Transform &x, bool hide_unplaced) override;
  std::vector<std::string> Warnings() override;
  HostStats Stats() override;
  void StartApp() override;

  struct Core;

 private:
  std::shared_ptr<Core> core_;
};

}  // namespace monado
}  // namespace lhsync
