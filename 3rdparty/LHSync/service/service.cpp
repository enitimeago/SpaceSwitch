#include "service/service.h"

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <mutex>
#include <set>
#include <system_error>
#include <thread>

#include "core/engine/engine.h"
#include "core/engine/record_lines.h"
#include "core/engine/recorder.h"
#include "core/engine/settings.h"
#include "core/gravity/gravity_filter.h"
#include "core/util/device_id.h"
#include "core/util/files.h"
#include "core/util/json.h"
#include "core/util/modules.h"
#include "core/util/strings.h"
#include "core/rig/registry.h"
#include "core/util/version.h"
#include "platform/clock.h"
#include "platform/endpoint.h"
#include "platform/net.h"
#include "platform/paths.h"
#include "platform/process.h"
#include "service/activation.h"
#include "service/control_server.h"
#include "service/controller_relay.h"
#include "service/headset_link.h"
#include "service/headset_registry.h"
#include "service/log_file.h"
#include "service/recordings.h"
#include "service/relay_key.h"
#include "service/report.h"
#include "service/status_message.h"

namespace lhsync {

namespace {

namespace fs = std::filesystem;

constexpr double kTickS = 0.05;          // worker period, 20 Hz
constexpr double kHmdEveryS = 0.5;       // Host::Hmd() reads, 2 Hz
constexpr double kEndpointEveryS = 1.0;  // tries for a control endpoint another LHSync has
constexpr double kStatusEveryS = 0.25;   // status messages, 4 Hz
constexpr double kGravityStepS = 1.0;    // GravityFilter::Step on the worker
constexpr double kGravityProcessS = 0.25;  // GravityFilter::Process on the gravity thread
constexpr double kDevicesEveryS = 1.0;   // Host::Devices() reads while the host is started
constexpr double kImuRetryS = 5.0;       // an IMU source that failed or ended is opened again after this
constexpr double kCalibrationRetryS = 10.0;  // a device without a calibration is asked again after this
constexpr double kHeadSampleHoldS = 0.1;  // host head poses are skipped this long after the last taken head sample
constexpr int kHeadSamplesMax = 256;

#ifdef _WIN32
const char kOs[] = "windows";
#else
const char kOs[] = "linux";
#endif

fs::path U8(const std::string &p) {
#if defined(__cpp_char8_t)
  return fs::path(std::u8string(p.begin(), p.end()));
#else
  return fs::u8path(p);
#endif
}

}  // namespace

struct Service::Impl : HostPoseSink, EventSink {
  Host &host;
  ServiceOptions opt;
  std::string data_dir, endpoint;

  std::unique_ptr<StationSource> openhouse;
  std::vector<std::unique_ptr<StationSource>> sources;
  std::vector<std::unique_ptr<ImuProvider>> providers;  // host-added first; the built-in ones appended at host start
  HeadSampleSource *head_source = nullptr;

  LogFile log;
  Recorder recorder;
  Engine::Config engine_cfg;  // the engine's configuration; the M record holds it
  ControlServer control;
  std::unique_ptr<Engine> engine;
  std::unique_ptr<GravityFilter> gravity;
  std::unique_ptr<HeadsetLink> link;
  std::unique_ptr<ControllerRelay> relay;
  Settings settings;

  // Controller relay (worker state).
  RelayKey relay_key{};
  bool have_relay_key = false;
  bool capture_on = false;         // Host::SetInputCapture(true) succeeded and was not ended
  double next_capture = 0;         // s, time of the next SetInputCapture(true) after a failure
  std::string capture_error;       // reason of the last failure; "" after a success
  LinkRelay part_relay = LinkRelay::None;  // relay of the last hello

  bool started = false;
  bool serving = false;  // the control endpoint is this service's (worker state)
  std::atomic<bool> run{false};
  std::thread worker, gravity_thread;

  // Worker state.
  Activation activation;
  HmdInfo hmd;
  double next_hmd = 0, next_status = 0, next_gravity = 0, next_devices = 0, next_host_start = 0;
  bool host_started = false, app_started = false;
  uint64_t sessions_seen = 0;
  std::string driver;
  std::map<std::string, std::string> serial_of;  // station device id -> serial
  StatusInput last_status;
  bool have_status = false;
  std::vector<Module> modules;       // the built-in modules, then those of <data folder>/modules
  std::string module_faults_said;    // the faults of the last load, as reported

  // Head samples (pose threads).
  std::mutex head_m;
  double head_took = -1e18;

  // Gravity thread inputs and outputs.
  std::mutex imu_m;
  std::vector<HostDevice> devices;
  bool devices_new = false;
  std::vector<std::string> uncalibrated;
  // Gravity thread only.
  struct OpenSource {
    std::unique_ptr<ImuSource> src;
  };
  std::map<std::string, OpenSource> open_sources;
  std::map<std::string, size_t> provider_of;  // source key -> provider index
  std::map<std::string, double> retry_at;     // source key -> time of the next open
  struct DevCal {
    std::string serial, key;
    bool has = false;
    double next = 0;
  };
  std::map<int, DevCal> dev_cal;

  Impl(Host &h, ServiceOptions o) : host(h), opt(std::move(o)) {}

  double Now() const { return platform::MonotonicSeconds(); }

  // The built-in modules and those of <data folder>/modules. A changed list of faulty folders is reported once.
  void LoadModules() {
    size_t n = 0;
    const HeadsetManifest *list = HeadsetManifests(&n);
    std::vector<Module> all = BuiltinModules(list, n, LHSYNC_VERSION);
    std::vector<ModuleFault> faults;
    LoadModuleFolder(JoinPath(data_dir, "modules"), all, faults);
    modules = std::move(all);
    std::string said;
    for (const ModuleFault &f : faults) said += f.folder + "\n" + f.reason + "\n";
    if (said == module_faults_said) return;
    module_faults_said = said;
    for (const ModuleFault &f : faults) Emit("module.invalid", {FStr("folder", f.folder), FStr("reason", f.reason)});
  }

  void Emit(const char *code, std::vector<Field> fields) { OnEvent(Event{Now(), code, std::move(fields)}); }

  // EventSink: every event to the log file, the recorder and the control clients.
  void OnEvent(const Event &e) override {
    std::string text = FormatEvent(e);
    double t = e.t > 0 ? e.t : Now();
    log.Write(text);
    recorder.Write(t, "E " + text);
    if (control.running()) {
      JsonWriter w;
      w.BeginObject().Key("type").Str("event").Key("t").Num(t).Key("code").Str(e.code ? e.code : "");
      w.Key("text").Str(text).Key("fields").BeginObject();
      for (const Field &f : e.fields) w.Key(f.key ? f.key : "").Str(f.value);
      w.EndObject().EndObject();
      control.Broadcast(w.str());
    }
  }

  // HostPoseSink.
  void OnHeadPose(double t, const Quat &q, V3 p) override {
    relay->OnHeadPose(q, p);
    if (head_source) {
      std::lock_guard<std::mutex> g(head_m);
      HeadSample s[kHeadSamplesMax];
      int n = head_source->Read(s, kHeadSamplesMax);
      double now = Now();
      if (n > 0) {
        bool all = true;
        for (int i = 0; i < n; i++) all = engine->OnHeadSample(s[i].headset_s, s[i].q, s[i].p, now) && all;
        if (all) {
          head_took = now;
          return;
        }
      } else if (n == 0 && now - head_took < kHeadSampleHoldS) {
        return;
      }
    }
    engine->OnHeadPose(t, q, p);
  }

  void OnDevicePose(int device, double t, V3 p, const Quat &q) override {
    relay->OnDevicePose(device, p, q);
    engine->OnBodyPose(device, t, p);
    gravity->OnPose(device, t, p, q);
  }

  std::string HelloJson() const {
    JsonWriter w;
    w.BeginObject().Key("type").Str("hello").Key("protocol").Int(1).Key("version").Str(LHSYNC_VERSION);
    w.Key("pid").Int(platform::CurrentPid()).Key("host").Str(host.name()).Key("os").Str(kOs);
    w.Key("data_dir").Str(data_dir).EndObject();
    return w.str();
  }

  std::string MetaJson(const LinkStatus &ls) const {
    JsonWriter w;
    w.BeginObject().Key("lhsync").Str(LHSYNC_VERSION).Key("headset").BeginObject();
    w.Key("model").Str(ls.model).Key("id").Str(ls.id).Key("firmware").Str(ls.firmware).Key("part").Str(ls.part);
    w.EndObject().Key("streamer").Str(hmd.streamer).Key("lighthouse").Str(driver);
    JVal s;
    if (JParse(SettingsJson(settings), s)) w.Key("settings").Value(s);
    WriteEngineConfig(w, engine_cfg);
    w.EndObject();
    return w.str();
  }

  bool Start(std::string *error) {
    data_dir = opt.data_dir.empty() ? platform::DataDir() : opt.data_dir;
    endpoint = opt.endpoint_name.empty() ? platform::ControlEndpointName() : opt.endpoint_name;
    if (data_dir.empty()) {
      if (error) *error = "no data folder";
      return false;
    }
    if (!platform::CreateDirs(data_dir)) {
      if (error) *error = "the data folder cannot be created";
      return false;
    }
    log.Open(data_dir);
    bool in_use = false;
    std::string err;
    if (control.Start(endpoint, HelloJson(), &in_use, &err)) {
      Serve();
    } else if (in_use) {
      Emit("service.already_running", {FStr("endpoint", endpoint)});
    } else {
      if (error) *error = "control endpoint: " + err;
      log.Close();
      return false;
    }
    started = true;
    run = true;
    worker = std::thread([this] { Worker(); });
    return true;
  }

  // The rest of the start, once this service has the control endpoint.
  void Serve() {
    serving = true;
    LoadSettings(data_dir, settings, this);
    settings_level_ = settings.level_with_imu;
    Emit("service.started", {FStr("version", LHSYNC_VERSION), FStr("host", host.name()), FStr("os", kOs),
                             FStr("data_dir", platform::LogPath(data_dir))});

    engine_cfg.data_dir = data_dir;
    engine = std::make_unique<Engine>(engine_cfg, *this);
    engine->SetRecorder(&recorder);
    gravity = std::make_unique<GravityFilter>(data_dir, this);
    gravity->SetRecord([this](double t, const std::string &line) { recorder.Write(t, line); });
    gravity->SetTimeText([] { return LocalTimeText(); });
    gravity->SetCalibration([this](const std::string &serial, const std::string &key, ImuCalibration *out) {
      return Calibrate(serial, key, out);
    });
    gravity->SetEnabled(settings.level_with_imu);
    if (opt.openhouse_room) openhouse = MakeOpenHouseRoomSource(opt.openhouse_mapping);
    LoadModules();

    LinkConfig lc;
    lc.tcp_port = opt.link_tcp_port;
    lc.udp_port = opt.link_udp_port;
    lc.targets = opt.discovery_targets;
    lc.registry_path = JoinPath(data_dir, "headsets.json");
    lc.reply_window_s = opt.link_reply_window_s;
    lc.quiet_s = opt.link_quiet_s;
    lc.quiet_again_s = opt.link_quiet_again_s;
    lc.silent_s = opt.link_silent_s;
    lc.fast_for_s = opt.search_fast_for_s;
    link = std::make_unique<HeadsetLink>(lc, *engine, *this);
    link->SetHosts(settings.hosts);
    relay = std::make_unique<ControllerRelay>(host, *link);
    recorder.SetMeta(Now(), MetaJson(LinkStatus()));
    if (settings.controller_relay) {
      UseRelayKey();
      if (settings.enabled && have_relay_key) Capture(Now());
    }
    link->Start();
  }

  void Stop() {
    if (!started) return;
    started = false;
    run = false;
    if (worker.joinable()) worker.join();
    if (relay) relay->Stop();
    if (gravity_thread.joinable()) gravity_thread.join();
    for (auto &kv : open_sources) kv.second.src->Stop();
    open_sources.clear();
    if (link) link->Stop();
    if (capture_on) {
      host.SetInputCapture(false, nullptr);
      capture_on = false;
    }
    if (host_started) {
      host.Stop();
      host_started = false;
    }
    if (serving) Emit("service.stopped", {});
    control.Stop();
    if (recorder.recording()) recorder.Close();
    if (engine) engine->SetRecorder(nullptr);
    log.Close();
  }

  // ---------------------------------------------------------------------------------------------------------------
  // Worker

  void Worker() {
    // Another LHSync of this user has the endpoint, lhsync-monado or SteamVR's driver. It is free once that one ends.
    for (double next_try = Now() + kEndpointEveryS; run && !serving; platform::SleepMs(20)) {
      if (Now() < next_try) continue;
      next_try = Now() + kEndpointEveryS;
      if (control.Start(endpoint, HelloJson(), nullptr, nullptr)) Serve();
    }
    double next = Now();
    while (run) {
      double now = Now();
      Tick(now);
      next += kTickS;
      double wait = next - Now();
      if (wait < -1) next = Now();
      if (wait > 0) platform::SleepMs((int)(wait * 1000) + 1);
    }
  }

  void Tick(double now) {
    for (ControlCommand &c : control.TakeCommands()) Command(c);

    if (now >= next_hmd) {
      next_hmd = now + kHmdEveryS;
      if (activation.mode() != ActivationMode::LighthouseHmd) {
        HmdInfo h = host.Hmd();
        if (h.streamer != hmd.streamer) {
          engine->SetStreamer(h.streamer);
          link->SetStreamer(h.streamer);
        }
        if (h.model != hmd.model || h.serial != hmd.serial)
          link->SetHmdModel(ModelForHmd(modules, h.model + " " + h.serial));
        if (h.present != hmd.present || h.streamer != hmd.streamer || h.model != hmd.model)
          Emit("hmd.found", {FBool("present", h.present), FBool("lighthouse_tracked", h.lighthouse_tracked),
                             FStr("model", h.model), FStr("streamer", h.streamer)});
        hmd = h;
      }
    }
    LinkStatus ls = link->Status();
    bool linked = ls.hello && ls.state == LinkState::Connected;
    ActivationMode before = activation.mode();
    ActivationMode mode = activation.Update(hmd, settings.enabled, linked);
    if (mode != before) {
      Emit("service.mode", {FStr("mode", ActivationModeName(mode))});
      if (mode == ActivationMode::Searching) LoadModules();
    }
    link->SetWanted(mode == ActivationMode::Searching || mode == ActivationMode::Linked);

    if (ls.sessions != sessions_seen && ls.hello) {
      sessions_seen = ls.sessions;
      LoadModules();
      recorder.SetMeta(now, MetaJson(ls));
      if (settings.record_sessions && !recorder.recording()) StartRecording(nullptr);
    }
    if (sessions_seen > 0 && !host_started && mode != ActivationMode::LighthouseHmd && now >= next_host_start) {
      std::string err;
      if (host.Start(this, &err)) {
        host_started = true;
        Emit("host.started", {FStr("host", host.name())});
        gravity_thread = std::thread([this] { GravityLoop(); });
      } else {
        next_host_start = now + opt.host_start_retry_s;
        Emit("host.start_failed", {FStr("host", host.name()), FStr("error", err),
                                   FNum("retry_s", opt.host_start_retry_s, 1)});
      }
    }
    if (!app_started && mode != ActivationMode::LighthouseHmd) {
      bool any = false, with = false;
      link->Remembered(&any, &with);
      if (ShouldStartApp(mode, any, with)) {
        app_started = true;
        Emit("app.start", {FStr("mode", ActivationModeName(mode))});
        host.StartApp();
      }
    }

    Relay(now, mode, ls);
    if (sessions_seen > 0) {
      if (host_started) Stations(now);
      Transform x = engine->Tick(now);
      if (!settings.enabled) x = Transform();
      relay->SetTransform(x);
      if (host_started) host.Apply(x, settings.hide_unplaced && ls.state == LinkState::Connected);
      if (host_started && now >= next_devices) {
        next_devices = now + kDevicesEveryS;
        std::vector<HostDevice> d = host.Devices();
        std::lock_guard<std::mutex> g(imu_m);
        devices = d;
        devices_new = true;
      }
      if (host_started && now >= next_gravity) {
        next_gravity = now + kGravityStepS;
        // Called with level_with_imu off too: the step then takes the tilt away, and applies it again once the setting is
        // on.
        GravityRef ref;
        ref.ok = engine->GravityFrame(ref.C, ref.turn, ref.key);
        bool on = false;
        M3 tilt;
        if (gravity->Step(now, ref, on, tilt)) engine->SetGravity(on, tilt);
      }
    }

    if (now >= next_status) {
      next_status = now + kStatusEveryS;
      Status(now, mode, ls);
    }
  }

  // ---------------------------------------------------------------------------------------------------------------
  // Controller relay

  // Reads this PC's relay key, or writes a new one, and hands it to the link.
  void UseRelayKey() {
    if (!have_relay_key) {
      have_relay_key = EnsureRelayKey(data_dir, relay_key);
      Emit("relay.key", {FBool("ok", have_relay_key)});
    }
    link->SetRelay(settings.controller_relay && have_relay_key, have_relay_key ? &relay_key : nullptr);
  }

  // Starts the host's input capture; after a failure the next start is host_start_retry_s later.
  void Capture(double now) {
    if (capture_on || now < next_capture) return;
    std::string err;
    capture_on = host.SetInputCapture(true, &err);
    if (!capture_on) next_capture = now + opt.host_start_retry_s;
    if (capture_on || err != capture_error)
      Emit("relay.capture", capture_on ? std::vector<Field>{FBool("on", true)}
                                       : std::vector<Field>{FBool("on", false), FStr("error", err)});
    capture_error = capture_on ? std::string() : err;
  }

  void EndCapture() {
    next_capture = 0;
    capture_error.clear();
    if (!capture_on) return;
    host.SetInputCapture(false, nullptr);
    capture_on = false;
    Emit("relay.capture", {FBool("on", false)});
  }

  // The capture runs while the settings controller_relay and enabled are on and this PC has a key, except with a
  // lighthouse-tracked HMD and after a hello of a part that takes no relay lines of this PC; lines go out while the
  // part answered the relay hello.
  void Relay(double now, ActivationMode mode, const LinkStatus &ls) {
    if (ls.hello) part_relay = ls.relay;
    bool wanted = settings.controller_relay && settings.enabled && have_relay_key;
    bool part_takes = sessions_seen == 0 || part_relay == LinkRelay::Offered || part_relay == LinkRelay::Ready;
    if (wanted && mode != ActivationMode::LighthouseHmd && part_takes) Capture(now);
    else EndCapture();
    relay->SetActive(capture_on && ls.hello && ls.relay == LinkRelay::Ready);
  }

  bool stations_level = false;

  void Stations(double now) {
    StationSnapshot snap;
    std::string drv;
    bool got = false;
    if (openhouse && openhouse->Read(now, snap)) {
      got = true;
      drv = openhouse->name();
    }
    for (size_t i = 0; !got && i < sources.size(); i++) {
      if (sources[i]->Read(now, snap)) {
        got = true;
        drv = sources[i]->name();
      }
    }
    StationSnapshot listed;
    bool host_has = host.Stations(listed);
    if (!got) {
      drv = host.name();
      if (host_has) snap = listed;
      else snap = StationSnapshot();
    } else if (host_has) {
      for (StationPose &s : snap.stations) {
        for (const StationPose &h : listed.stations) {
          if (h.serial != s.serial) continue;
          if (s.channel == 0) s.channel = h.channel;
          if (s.generation == Generation::Unknown) s.generation = h.generation;
        }
      }
    }
    host.Complete(snap);
    if (drv != driver) {
      driver = drv;
      Emit("stations.source", {FStr("driver", drv), FStr("origin", StationOriginName(snap.origin))});
      recorder.SetMeta(now, MetaJson(link->Status()));
    }
    serial_of.clear();
    for (StationPose &s : snap.stations) {
      std::string id = DeviceId(s.serial);
      serial_of[id] = s.serial;
      s.serial = id;
    }
    stations_level = snap.level;
    engine->SetStations(snap);
  }

  std::string StateName(ActivationMode mode, const LinkStatus &ls, const EngineStatus &es) const {
    switch (mode) {
      case ActivationMode::NoHmd: return "no_hmd";
      case ActivationMode::LighthouseHmd: return "lighthouse_hmd";
      case ActivationMode::Disabled: return "disabled";
      case ActivationMode::Searching:
        return ls.state == LinkState::Connecting || ls.state == LinkState::Connected ? "connecting" : "searching";
      default:
        if (!ls.error_code.empty()) return "part_error";
        return EngineStateName(es.state);
    }
  }

  void Status(double now, ActivationMode mode, const LinkStatus &ls) {
    StatusInput in;
    in.t = now;
    in.hmd = hmd;
    in.link = ls;
    in.default_tcp_port = opt.link_tcp_port;
    in.engine = engine->GetStatus(now);
    if (in.engine.level_source == LevelSource::Imu) in.engine.level_sd_deg = gravity->LastFit().sd;
    in.state = StateName(mode, ls, in.engine);
    in.lighthouse_driver = driver.empty() ? host.name() : driver;
    in.serial_of = serial_of;
    {
      std::lock_guard<std::mutex> g(imu_m);
      in.uncalibrated = uncalibrated;
    }
    if (host_started) in.host_stats = host.Stats();
    in.recording = recorder.recording();
    in.recording_path = in.recording ? platform::LogPath(recorder.path()) : "";
    in.relay_capture = capture_on;
    in.relay_error =
        settings.controller_relay && !have_relay_key ? "the relay key file cannot be written" : capture_error;
    in.relay_hands = relay->hands();
    in.settings = settings;
    if (mode != ActivationMode::LighthouseHmd) in.warnings = host.Warnings();
    if (mode == ActivationMode::Searching && ls.search_since >= 0 && now - ls.search_since >= opt.search_fast_for_s) {
      bool any = false, with = false;
      link->Remembered(&any, &with);
      if (!any) in.warnings.push_back("no_part");
    }
    if (mode == ActivationMode::Linked) {
      const Module *m = ModuleForHeadset(modules, ls.codename, ls.model);
      if (m && m->Installable()) in.ships = m->version;
      if (!ls.part.empty() && !in.ships.empty() && VersionLess(ls.part, in.ships)) in.warnings.push_back("part_old");
    }
    // No level source: the cameras level with three stations or more, the gravity filter with an open IMU source, and
    // some stations come levelled.
    if (!stations_level && mode == ActivationMode::Linked && in.engine.level_source == LevelSource::None &&
        in.engine.stations_listed == 2 && imu_sources_open_.load() == 0)
      in.warnings.push_back("level_none");
    control.Broadcast(StatusJson(in, false));
    last_status = in;
    have_status = true;
  }

  // ---------------------------------------------------------------------------------------------------------------
  // Gravity thread

  bool Calibrate(const std::string &serial, const std::string &key, ImuCalibration *out) {
    auto it = open_sources.find(key);
    if (it != open_sources.end() && it->second.src->Calibration(serial, out)) return true;
    for (auto &p : providers)
      if (p->Calibration(serial, key, out)) return true;
    return false;
  }

  void GravityLoop() {
    if (opt.builtin_imu) {
      providers.push_back(MakeDoormanProvider());
      providers.push_back(MakeValveReceiverProvider());
      providers.push_back(MakeDeviceConfigProvider());
    }
    double next = Now();
    while (run) {
      double now = Now();
      std::vector<HostDevice> devs;
      bool fresh = false;
      {
        std::lock_guard<std::mutex> g(imu_m);
        if (devices_new) {
          devs = devices;
          devices_new = false;
          fresh = true;
        }
      }
      if (fresh) Devices(devs, now);
      gravity->SetEnabled(settings_level_.load());
      gravity->Process(now);
      Sources(now);
      next += kGravityProcessS;
      double wait = next - Now();
      if (wait < -1) next = Now();
      if (wait > 0) platform::SleepMs((int)(wait * 1000) + 1);
    }
    for (auto &kv : open_sources) kv.second.src->Stop();
    open_sources.clear();
    imu_sources_open_.store(0);
  }

  std::atomic<bool> settings_level_{true};
  std::atomic<int> imu_sources_open_{0};  // open IMU sources (written by the gravity thread)

  void Devices(const std::vector<HostDevice> &devs, double now) {
    std::set<int> present;
    for (const HostDevice &d : devs) {
      present.insert(d.id);
      std::string key;
      size_t prov = 0;
      for (size_t i = 0; i < providers.size() && key.empty(); i++) {
        key = providers[i]->SourceFor(d);
        prov = i;
      }
      if (!key.empty()) provider_of[key] = prov;
      DevCal &c = dev_cal[d.id];
      if (c.serial != d.serial || c.key != key) {
        c.serial = d.serial;
        c.key = key;
        c.has = false;
        c.next = 0;
        gravity->SetDevice(d.id, d.serial, key);
      }
      if (!key.empty() && !c.has && now >= c.next) {
        ImuCalibration cal;
        c.has = Calibrate(d.serial, key, &cal);
        c.next = now + kCalibrationRetryS;
      }
    }
    for (auto it = dev_cal.begin(); it != dev_cal.end();) {
      if (!present.count(it->first)) {
        gravity->SetDevice(it->first, std::string(), std::string());
        it = dev_cal.erase(it);
      } else {
        ++it;
      }
    }
    std::vector<std::string> unc;
    for (auto &kv : dev_cal)
      if (!kv.second.key.empty() && !kv.second.has) unc.push_back(kv.second.serial);
    std::lock_guard<std::mutex> g(imu_m);
    uncalibrated = unc;
  }

  void Sources(double now) {
    std::set<std::string> wanted;
    if (settings_level_) wanted = gravity->WantedSources();
    for (auto it = open_sources.begin(); it != open_sources.end();) {
      bool done = it->second.src->Done();
      if (done || !wanted.count(it->first)) {
        it->second.src->Stop();
        Emit("imu.closed", {FStr("source", DeviceId(it->first)), FBool("ended", done)});
        if (done) retry_at[it->first] = now + kImuRetryS;
        it = open_sources.erase(it);
      } else {
        ++it;
      }
    }
    for (const std::string &key : wanted) {
      if (open_sources.count(key) || now < retry_at[key]) continue;
      auto p = provider_of.find(key);
      if (p == provider_of.end() || p->second >= providers.size()) continue;
      std::unique_ptr<ImuSource> src = providers[p->second]->Open(key);
      if (src && src->Start(gravity.get())) {
        Emit("imu.opened", {FStr("source", DeviceId(key))});
        open_sources[key].src = std::move(src);
      } else {
        retry_at[key] = now + kImuRetryS;
      }
    }
    imu_sources_open_.store((int)open_sources.size());
  }

  // ---------------------------------------------------------------------------------------------------------------
  // Commands

  void Command(ControlCommand &c) {
    std::string err;
    bool ok = true;
    const JVal &m = c.msg;
    auto on_field = [&](bool *on) -> bool {
      const JVal *v = m.get("on");
      if (!v || v->t != JVal::Bool) {
        err = "on is not true or false";
        return false;
      }
      *on = v->b;
      return true;
    };
    if (c.cmd == "pause") {
      bool on = false;
      ok = on_field(&on);
      if (ok) {
        engine->SetPaused(on);
        Emit("alignment.paused", {FBool("on", on)});
      }
    } else if (c.cmd == "realign") {
      engine->Realign();
    } else if (c.cmd == "reset_room") {
      engine->ResetRoom();
    } else if (c.cmd == "record") {
      bool on = false;
      ok = on_field(&on);
      if (ok) {
        if (on) ok = StartRecording(&err);
        else StopRecording();
      }
    } else if (c.cmd == "save_report") {
      ok = SaveReport(&err);
    } else if (c.cmd == "set") {
      const JVal *k = m.get("key");
      const JVal *v = m.get("value");
      if (!k || k->t != JVal::Str) {
        ok = false;
        err = "key is not a string";
      } else if (!v) {
        ok = false;
        err = "value is missing";
      } else {
        ok = Set(k->s, *v, &err);
      }
    } else if (c.cmd == "choose_headset") {
      // The id is in "headset", or in a string member "id" (the command's own "id" is a number).
      const JVal *h = m.get("headset");
      if (!h || h->t != JVal::Str)
        for (auto &kv : m.o)
          if (kv.first == "id" && kv.second.t == JVal::Str) h = &kv.second;
      std::string id = h && h->t == JVal::Str ? h->s : std::string();
      bool valid = id == "auto" || (id.size() == 8 && id.find_first_not_of("0123456789abcdef") == std::string::npos);
      if (!valid) {
        ok = false;
        err = "headset is not a device id or auto";
      } else {
        link->Choose(id);
        Emit("headset.chosen", {FStr("id", id), FStr("streamer", hmd.streamer)});
      }
    } else if (c.cmd == "update_headset") {
      ok = link->RequestUpdate(&err);
      if (ok) Emit("headset.update_requested", {FStr("id", link->Status().id)});
    } else {
      ok = false;
      err = c.cmd.empty() ? "cmd is missing" : "unknown command " + c.cmd;
    }
    control.Reply(c.client, c.id, ok, err);
  }

  bool Set(const std::string &key, const JVal &value, std::string *err) {
    Settings s = settings;
    if (!SetSetting(s, key, value, err)) return false;
    settings = s;
    SaveSettings(data_dir, settings, this);
    Emit("settings.changed",
         {FStr("key", key), FStr("value", key == "hosts" ? Fmt("%d entries", (int)settings.hosts.size()) : JWrite(value))});
    link->SetHosts(settings.hosts);
    if (key == "controller_relay") {
      if (settings.controller_relay) UseRelayKey();
      else link->SetRelay(false, have_relay_key ? &relay_key : nullptr);
    }
    settings_level_ = settings.level_with_imu;
    if (key == "record_sessions" && settings.record_sessions && sessions_seen > 0 && !recorder.recording())
      StartRecording(nullptr);
    return true;
  }

  bool StartRecording(std::string *err) {
    if (recorder.recording()) return true;
    std::string dir = JoinPath(data_dir, "recordings");
    platform::CreateDirs(dir);
    std::vector<fs::path> old;
    std::error_code ec;
    for (auto &e : fs::directory_iterator(U8(dir), ec))
      if (e.path().extension() == ".lhrec") old.push_back(e.path());
    std::sort(old.begin(), old.end());  // the names are start times: oldest first
    std::vector<uint64_t> sizes;
    for (const fs::path &f : old) {
      uint64_t size = (uint64_t)fs::file_size(f, ec);
      sizes.push_back(ec ? 0 : size);
    }
    size_t drop = RecordingsToDrop(sizes);
    for (size_t i = 0; i < drop; i++) fs::remove(old[i], ec);
    std::string path = JoinPath(dir, platform::WallTimeForFileName() + ".lhrec");
    recorder.SetMeta(Now(), MetaJson(link->Status()));
    std::string e;
    if (!recorder.Open(path, &e)) {
      Emit("recording.failed", {FStr("path", platform::LogPath(path))});
      if (err) *err = e;
      return false;
    }
    Emit("recording.started", {FStr("path", platform::LogPath(path))});
    return true;
  }

  void StopRecording() {
    if (!recorder.recording()) return;
    std::string path = recorder.path();
    recorder.Close();
    Emit("recording.stopped", {FStr("path", platform::LogPath(path))});
  }

  std::string VersionsJson(const LinkStatus &ls) const {
    JsonWriter w(2);
    w.BeginObject().Key("lhsync").Str(LHSYNC_VERSION).Key("control_protocol").Int(1).Key("link_protocol").Int(1);
    w.Key("host").Str(host.name()).Key("os").Str(kOs).Key("headset").BeginObject();
    w.Key("model").Str(ls.model).Key("id").Str(ls.id).Key("firmware").Str(ls.firmware).Key("part").Str(ls.part);
    w.Key("module").Str(ls.module).EndObject().EndObject();
    return w.str() + "\n";
  }

  bool SaveReport(std::string *err) {
    std::string dir = JoinPath(data_dir, "reports");
    platform::CreateDirs(dir);
    std::string stamp = platform::WallTimeForFileName();
    std::string path = JoinPath(dir, "LHSync-report-" + stamp + ".zip");
    std::string dump_path = JoinPath(dir, "recording-" + stamp + ".lhrec.tmp");
    ZipWriter z;
    std::string text;
    if (recorder.Dump(dump_path, nullptr) && ReadFile(dump_path, text)) z.Add("recording.lhrec", text);
    else Emit("report.no_recording", {FStr("path", platform::LogPath(dump_path))});
    std::error_code ec;
    fs::remove(U8(dump_path), ec);
    std::string log_path = JoinPath(data_dir, "lhsync.log");
    if (ReadFile(log_path + ".old", text)) z.Add("lhsync.log.old", text);
    if (ReadFile(log_path, text)) z.Add("lhsync.log", text);
    z.Add("settings.json", SettingsJson(settings) + "\n");
    if (ReadFile(JoinPath(data_dir, "room.json"), text)) z.Add("room.json", text);
    if (have_status) z.Add("status.json", StatusJson(last_status, true) + "\n");
    z.Add("versions.json", VersionsJson(link->Status()));
    if (!WriteFileAtomic(path, z.Finish())) {
      if (err) *err = "the report file cannot be written";
      Emit("report.failed", {FStr("path", platform::LogPath(path))});
      return false;
    }
    Emit("report.saved", {FStr("path", platform::LogPath(path)), FInt("entries", (int64_t)z.entries())});
    return true;
  }
};

Service::Service(Host &host, ServiceOptions options) : impl_(new Impl(host, std::move(options))) {}

Service::~Service() { Stop(); }

void Service::AddStationSource(std::unique_ptr<StationSource> source) {
  if (source) impl_->sources.push_back(std::move(source));
}

void Service::AddImuProvider(std::unique_ptr<ImuProvider> provider) {
  if (provider) impl_->providers.push_back(std::move(provider));
}

void Service::SetHeadSampleSource(HeadSampleSource *source) { impl_->head_source = source; }

bool Service::Start(std::string *error) {
  return impl_->started || impl_->Start(error);
}

void Service::Stop() { impl_->Stop(); }

EventSink *Service::events() { return impl_.get(); }

}  // namespace lhsync
