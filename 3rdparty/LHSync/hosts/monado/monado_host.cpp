#include "hosts/monado/monado_host.h"

#include <stdlib.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <map>
#include <mutex>
#include <set>
#include <thread>

#include "core/util/files.h"
#include "core/util/strings.h"
#include "hosts/monado/receivers_file.h"
#include "hosts/monado/lighthousedb.h"
#include "hosts/monado/openhouse_telemetry.h"
#include "hosts/monado/openxr_session.h"
#include "hosts/monado/runtime_manifest.h"
#include "platform/clock.h"
#include "platform/paths.h"
#include "platform/process.h"

namespace lhsync {
namespace monado {

namespace {

bool IsLighthouseSerial(const std::string &s) { return s.rfind("LHR-", 0) == 0; }

std::string Text(const char *s) { return s ? s : ""; }

const char *XrResultText(XrResult r) {
  switch (r) {
    case XR_ERROR_RUNTIME_UNAVAILABLE: return "runtime_unavailable";
    case XR_ERROR_RUNTIME_FAILURE: return "runtime_failure";
    case XR_ERROR_EXTENSION_NOT_PRESENT: return "extension_not_present";
    case XR_ERROR_FORM_FACTOR_UNAVAILABLE: return "form_factor_unavailable";
    case XR_ERROR_FUNCTION_UNSUPPORTED: return "function_unsupported";
    case XR_ERROR_INITIALIZATION_FAILED: return "initialization_failed";
    case XR_ERROR_INSTANCE_LOST: return "instance_lost";
    default: return "error";
  }
}

}  // namespace

// An xdev space of an Index controller is at its grip: the device's pose times this (Monado's vive_poses.c, the same in
// every revision so far). Other lighthouse devices' spaces are the device's own.
Rigid IndexGrip(const std::string &name) {
  const bool right = name.find("Knuckles Right") != std::string::npos;
  if (!right && name.find("Knuckles Left") == std::string::npos) return Rigid();
  const double rad = 3.14159265358979323846 / 180, side = right ? -1 : 1;
  auto about = [rad](double deg, double x, double y, double z) {
    const double h = deg * rad / 2, s = std::sin(h);
    return Quat{std::cos(h), x * s, y * s, z * s};
  };
  return Rigid{about(0.303 * side, 0, 0, 1) * about(-2.071 * side, 0, 1, 0) * about(15.392, 1, 0, 0), V3{0, -0.015, 0.13}};
}

Rigid FromMnd(const mnd_pose_t &p) {
  return Rigid{Quat{p.orientation.w, p.orientation.x, p.orientation.y, p.orientation.z},
               V3{p.position.x, p.position.y, p.position.z}};
}

mnd_pose_t ToMnd(const Rigid &r) {
  mnd_pose_t p;
  Quat q = Normalized(r.q);
  p.orientation.x = (float)q.x;
  p.orientation.y = (float)q.y;
  p.orientation.z = (float)q.z;
  p.orientation.w = (float)q.w;
  p.position.x = (float)r.p.x;
  p.position.y = (float)r.p.y;
  p.position.z = (float)r.p.z;
  return p;
}

// ---------------------------------------------------------------------------------------------------- Core

struct MonadoHost::Core {
  explicit Core(MonadoHostOptions o)
      : opt(std::move(o)), db(opt.lighthousedb_path), openhouse(opt.openhouse_port) {}

  MonadoHostOptions opt;

  // Thread control.
  std::mutex life_m;
  std::thread thread;
  bool opened = false;
  std::atomic<bool> quit{false}, blocking{false}, connected{false};

  // Events. closed: Close returned; no event is emitted after it.
  std::mutex events_m;
  bool closed = false;

  // Runtime thread only.
  std::unique_ptr<XrApi> xr;
  std::unique_ptr<OpenXrSession> session;
  double next_connect = 0, next_devices = 0, next_offsets = 0;
  bool said_no_runtime = false;
  bool away = false;        // the headset is gone and the runtime is not
  double moved_at = 0;      // the headset's pose last changed
  Rigid head_at;
  bool have_head = false;
  std::string streamer;  // StreamerId at the last connection
  struct Dev {
    XrDevice xr;
    uint32_t origin = UINT32_MAX;
    bool hmd = false, lighthouse = false;
    int id = 0;  // HostDevice::id of a lighthouse device
    Rigid device_from_space;  // turns what its space gives into the device's own pose
  };
  std::vector<Dev> devs;
  std::map<std::string, int> id_of;  // serial -> HostDevice::id; kept for the process
  int next_id = 1;
  double rate_since = 0;
  uint64_t rate_count = 0;

  // libmonado: the object, its connection and the offsets written. Lock order: mnd_m before m.
  std::mutex mnd_m;
  std::unique_ptr<MonadoApi> mnd;
  bool mnd_connected = false;
  std::map<uint32_t, Rigid> written;        // origin -> offset written by this host
  std::map<uint32_t, double> changed_event;  // origin -> time of the last origin_offset_changed event
  std::atomic<uint64_t> writes{0};

  // State the callers read.
  mutable std::mutex m;
  bool session_running = false;
  HmdInfo hmd;
  std::vector<HostDevice> devices;
  std::vector<uint32_t> lh_origins;       // tracking origins that hold a lighthouse device
  std::map<uint32_t, std::string> origin_names;
  std::map<uint32_t, Rigid> found;  // origin -> offset read before this host wrote it
  std::map<uint32_t, Rigid> cur;    // origin -> offset in force
  Rigid stage;
  std::vector<std::string> warnings;
  std::atomic<double> poses_per_s{0};

  // Sink. held while a sink call runs.
  std::mutex sink_m;
  HostPoseSink *sink = nullptr;
  std::atomic<bool> started{false};

  // Stations (callers' thread).
  std::mutex db_m;
  LighthouseDbFile db;
  OpenhouseTelemetry openhouse;

  double Now() const { return opt.clock ? opt.clock() : platform::MonotonicSeconds(); }

  void Emit(const char *code, std::vector<Field> fields = {}) {
    std::lock_guard<std::mutex> g(events_m);
    if (closed || !opt.events) return;
    opt.events->OnEvent(Event{Now(), code, std::move(fields)});
  }

  void AddWarning(const std::string &code) {
    std::lock_guard<std::mutex> g(m);
    if (std::find(warnings.begin(), warnings.end(), code) == warnings.end()) warnings.push_back(code);
  }

  void NoRuntime(const std::string &reason) {
    if (said_no_runtime) return;
    said_no_runtime = true;
    Emit("monado.no_runtime", {FStr("reason", reason), FNum("retry_s", kRetryS, 0)});
  }

  // ---------------------------------------------------------------- runtime thread

  void Loop() {
    while (!quit.load()) {
      double now = Now();
      Step(now);
      int ms = 100;
      if (session && session->open()) ms = session->running() ? (int)(kPollS * 1000) : 50;
      for (int left = ms; left > 0 && !quit.load(); left -= 20) platform::SleepMs(std::min(left, 20));
    }
    Lose(Now(), false);
  }

  void Step(double now) {
    if (quit.load()) return;
    if (!session || !session->open()) {
      if (now < next_connect) return;
      next_connect = now + kRetryS;
      Connect(now);
      return;
    }
    if (!session->Pump()) {
      Emit("monado.session_lost", {FNum("retry_s", kRetryS, 0)});
      Lose(now, true);
      return;
    }
    if (now >= next_devices) {
      next_devices = now + kDevicesEveryS;
      ReadDevices();
    }
    if (now >= next_offsets) {
      next_offsets = now + kOffsetsEveryS;
      ReadOffsets();
    }
    bool running = session->running();
    {
      std::lock_guard<std::mutex> g(m);
      session_running = running;
    }
    if (running) Poll(now);
    if (streamer == "wivrn" && now - moved_at > (away ? kLookS : kStillS)) {
      if (!away) Emit("monado.headset_away");
      away = true;
      devs.clear();  // (their spaces go with the session)
      session->Close();
      next_connect = now + kAwayS;
      std::lock_guard<std::mutex> g(m);
      session_running = false;
    }
  }

  void Connect(double now) {
    std::string err;
    if (!xr) {
      if (opt.open_xr) xr = opt.open_xr(&err);
      else err = "no OpenXR loader";
      if (!xr) {
        NoRuntime(err);
        return;
      }
    }
    {
      std::lock_guard<std::mutex> g(mnd_m);
      if (!mnd) {
        if (opt.open_monado) mnd = opt.open_monado(&err);
        else err = "no libmonado";
        if (!mnd) {
          NoRuntime(err);
          return;
        }
      }
    }
    if (away) {
      // libmonado is still connected to the runtime the headset left. If that one ended and another runs, the offsets
      // written went with it.
      bool alive;
      {
        std::lock_guard<std::mutex> g(mnd_m);
        alive = mnd_connected && mnd->Alive();
      }
      if (!alive) {
        Emit("monado.session_lost", {FNum("retry_s", kRetryS, 0)});
        Lose(now, true);
        return;
      }
    }
    if (!session) session = std::make_unique<OpenXrSession>(*xr);
    std::string step;
    blocking.store(true);
    if (quit.load()) {
      blocking.store(false);
      return;
    }
    double before = Now();
    XrResult r = session->Open(&step);
    now += Now() - before;  // (WiVRn answers once a headset connects)
    blocking.store(false);
    if (quit.load()) {
      session->Close();
      return;
    }
    if (XR_FAILED(r)) {
      if (away) Lose(now, true);  // (the runtime has gone too)
      connected.store(false);
      NoRuntime(step + " " + XrResultText(r) + " (" + std::to_string((int)r) + ")");
      return;
    }
    bool ok;
    {
      std::lock_guard<std::mutex> g(mnd_m);
      ok = mnd_connected = (away && mnd_connected) || mnd->Connect();
    }
    if (!ok) {
      Lose(now, true);
      NoRuntime("libmonado cannot connect to the runtime service");
      return;
    }
    said_no_runtime = false;
    connected.store(true);
    streamer = Streamer();
    moved_at = now;
    have_head = false;
    next_devices = now;
    next_offsets = now;
    rate_since = now;
    rate_count = 0;
    if (!away) Emit("monado.connected", {FStr("runtime", session->runtime_name()), FStr("streamer", streamer)});
    ReadDevices();
    ReadOffsets();
  }

  std::string Streamer() {
    std::vector<std::string> texts;
    if (session) texts.push_back(session->runtime_name());
    if (opt.runtime_texts) {
      std::vector<std::string> more = opt.runtime_texts();
      texts.insert(texts.end(), more.begin(), more.end());
    }
    return StreamerId(texts);
  }

  // Closes the session and libmonado's root; offsets written are restored first.
  void Lose(double now, bool retry) {
    connected.store(false);
    away = false;
    {
      std::lock_guard<std::mutex> g(mnd_m);
      RestoreLocked("session_end");
      if (mnd && mnd_connected) mnd->Disconnect();
      mnd_connected = false;
      written.clear();
      std::lock_guard<std::mutex> g2(m);
      hmd = HmdInfo();
      devices.clear();
      lh_origins.clear();
      origin_names.clear();
      found.clear();
      cur.clear();
      stage = Rigid();
      session_running = false;
    }
    devs.clear();
    if (session) session->Close();
    if (retry) next_connect = now + kRetryS;
    poses_per_s.store(0);
  }

  void ReadDevices() {
    std::vector<XrDevice> list;
    bool changed = false;
    if (!session->Devices(&list, &changed)) list.clear();

    struct M {
      std::string name, serial;
      uint32_t origin = UINT32_MAX;
    };
    std::vector<M> ms;
    int32_t head = -1;
    std::map<uint32_t, std::string> names;
    std::set<uint32_t> lh;
    std::map<uint32_t, Rigid> offsets;
    {
      std::lock_guard<std::mutex> g(mnd_m);
      if (!mnd || !mnd_connected) return;
      uint32_t n = 0, no = 0;
      if (mnd->DeviceCount(&n) != MND_SUCCESS) n = 0;
      if (mnd->TrackingOriginCount(&no) != MND_SUCCESS) no = 0;
      for (uint32_t i = 0; i < no; i++) {
        const char *s = nullptr;
        if (mnd->TrackingOriginName(i, &s) == MND_SUCCESS) names[i] = Text(s);
      }
      if (mnd->DeviceFromRole("head", &head) != MND_SUCCESS) head = -1;
      ms.resize(n);
      for (uint32_t i = 0; i < n; i++) {
        uint32_t id = 0;
        const char *name = nullptr, *serial = nullptr;
        if (mnd->DeviceInfo(i, &id, &name) != MND_SUCCESS) name = nullptr;
        if (mnd->DeviceString(i, MND_PROPERTY_SERIAL_STRING, &serial) != MND_SUCCESS) serial = nullptr;
        uint32_t o = UINT32_MAX;
        if (mnd->DeviceU32(i, MND_PROPERTY_TRACKING_ORIGIN_U32, &o) != MND_SUCCESS) o = UINT32_MAX;
        ms[i] = M{Text(name), Text(serial), o};
        if (IsLighthouseSerial(ms[i].serial) && o != UINT32_MAX) lh.insert(o);
      }
      for (uint32_t o : lh) {
        mnd_pose_t p;
        if (mnd->TrackingOriginOffset(o, &p) == MND_SUCCESS) offsets[o] = FromMnd(p);
      }
    }

    std::vector<Dev> next;
    for (const XrDevice &x : list) {
      Dev d;
      d.xr = x;
      for (size_t i = 0; i < ms.size(); i++) {
        bool same = !x.serial.empty() ? ms[i].serial == x.serial : ms[i].name == x.name;
        if (!same) continue;
        d.origin = ms[i].origin;
        d.hmd = (int32_t)i == head;
        break;
      }
      d.lighthouse = IsLighthouseSerial(x.serial);
      if (d.lighthouse && !d.hmd) {
        auto it = id_of.find(x.serial);
        if (it == id_of.end()) it = id_of.emplace(x.serial, next_id++).first;
        d.id = it->second;
        d.device_from_space = Inverse(IndexGrip(x.name));
      }
      next.push_back(d);
    }

    HmdInfo h;
    if (head >= 0 && (size_t)head < ms.size()) {
      const M &hm = ms[(size_t)head];
      h.present = true;
      h.model = hm.name;
      h.serial = hm.serial;
      h.lighthouse_tracked = IsLighthouseSerial(hm.serial) || (hm.origin != UINT32_MAX && lh.count(hm.origin) > 0);
      h.streamer = streamer;
    }
    std::vector<HostDevice> hd;
    // The driver's own first: they're of this session.
    std::map<std::string, std::string> receivers = ReadReceiversFile(opt.driver_receivers);
    if (!lh.empty())
      for (auto &kv : openhouse.Get().receivers) receivers.insert(kv);
    for (const Dev &d : next)
      if (d.lighthouse && !d.hmd) hd.push_back(HostDevice{d.id, d.xr.serial, receivers[d.xr.serial]});
    std::sort(hd.begin(), hd.end(), [](const HostDevice &a, const HostDevice &b) { return a.id < b.id; });

    std::vector<std::string> new_devices;
    {
      std::lock_guard<std::mutex> g(m);
      if (changed) {
        for (const HostDevice &d : hd) {
          bool had = false;
          for (const HostDevice &o : devices) had = had || o.id == d.id;
          if (!had) new_devices.push_back(d.serial);
        }
      }
      hmd = h;
      devices = hd;
      lh_origins.assign(lh.begin(), lh.end());
      origin_names = names;
      for (auto &kv : offsets) {
        if (!found.count(kv.first)) found[kv.first] = kv.second;
        cur[kv.first] = kv.second;
      }
    }
    devs = std::move(next);
    if (changed && !away) Emit("monado.devices", {FInt("xdevs", (int64_t)list.size()), FInt("lighthouse", (int64_t)hd.size()),
                                         FInt("lighthouse_origins", (int64_t)lh.size()), FBool("hmd", h.present)});
  }

  void ReadOffsets() {
    std::lock_guard<std::mutex> g(mnd_m);
    if (!mnd || !mnd_connected) return;
    mnd_pose_t p;
    bool have_stage = mnd->ReferenceSpaceOffset(MND_SPACE_REFERENCE_TYPE_STAGE, &p) == MND_SUCCESS;
    Rigid st = have_stage ? FromMnd(p) : Rigid();
    std::vector<uint32_t> origins;
    {
      std::lock_guard<std::mutex> g2(m);
      origins = lh_origins;
    }
    std::map<uint32_t, Rigid> now_off;
    for (uint32_t o : origins)
      if (mnd->TrackingOriginOffset(o, &p) == MND_SUCCESS) now_off[o] = FromMnd(p);
    std::lock_guard<std::mutex> g2(m);
    if (have_stage) stage = st;
    for (auto &kv : now_off) {
      if (!found.count(kv.first)) found[kv.first] = kv.second;
      cur[kv.first] = kv.second;
    }
  }

  static bool Same(const Rigid &a, const Rigid &b) {
    return norm(a.p - b.p) < 1e-6 && fabs(a.q.w - b.q.w) + fabs(a.q.x - b.q.x) + fabs(a.q.y - b.q.y) + fabs(a.q.z - b.q.z) < 1e-6;
  }

  void Poll(double now) {
    // A playspace mover (WayVR) moves the stage, and its poses with it, from one moment to the next, up to every frame.
    // The offsets have to be those the poses were located with: read before and after, and again if they changed.
    struct At {
      const Dev *d;
      Rigid loc;
    };
    std::vector<At> at;
    Rigid st;
    std::map<uint32_t, Rigid> offsets;
    ReadOffsets();
    for (int tries = 0;; tries++) {
      {
        std::lock_guard<std::mutex> g(m);
        st = stage;
        offsets = cur;
      }
      at.clear();
      XrTime t = session->TimeAt(now);
      for (const Dev &d : devs) {
        if (!d.hmd && !d.lighthouse) continue;
        Rigid loc;
        if (session->Locate(d.xr.space, t, &loc)) at.push_back(At{&d, loc});
      }
      ReadOffsets();
      bool same;
      {
        std::lock_guard<std::mutex> g(m);
        same = Same(st, stage) && offsets.size() == cur.size();
        for (auto &kv : offsets) {
          auto it = cur.find(kv.first);
          same = same && it != cur.end() && Same(kv.second, it->second);
        }
      }
      if (same) break;
      if (tries == 3) return;  // (the next poll is a few ms away)
    }
    uint64_t n = 0;
    {
      std::lock_guard<std::mutex> g(sink_m);
      for (const At &a : at) {
        const Dev &d = *a.d;
        const Rigid &loc = a.loc;
        if (d.hmd && (!have_head || norm(loc.p - head_at.p) > 1e-6 || norm(V3{loc.q.x - head_at.q.x, loc.q.y - head_at.q.y, loc.q.z - head_at.q.z}) > 1e-6)) {
          if (have_head) {
            moved_at = now;
            if (away) Emit("monado.headset_back");
            away = false;
          }
          have_head = true;
          head_at = loc;
        }
        if (d.hmd && away) continue;  // (where it was when it left)
        Rigid global = st * loc;
        n++;
        if (!sink) continue;
        if (d.hmd) {
          sink->OnHeadPose(now, global.q, global.p);
        } else {
          auto it = offsets.find(d.origin);
          Rigid raw = it == offsets.end() ? global : Inverse(it->second) * global;
          raw = raw * d.device_from_space;
          sink->OnDevicePose(d.id, now, raw.p, raw.q);
        }
      }
    }
    rate_count += n;
    if (now - rate_since >= 1) {
      poses_per_s.store(rate_count / (now - rate_since));
      rate_since = now;
      rate_count = 0;
    }
  }

  // ---------------------------------------------------------------- offsets (any thread, mnd_m held)

  std::string OriginName(uint32_t o) {
    std::lock_guard<std::mutex> g(m);
    auto it = origin_names.find(o);
    return it == origin_names.end() ? std::to_string(o) : it->second;
  }

  bool WriteLocked(uint32_t o, const Rigid &r) {
    mnd_pose_t p = ToMnd(r);
    if (mnd->SetTrackingOriginOffset(o, &p) != MND_SUCCESS) return false;
    writes.fetch_add(1);
    std::lock_guard<std::mutex> g(m);
    cur[o] = FromMnd(p);
    return true;
  }

  void RestoreLocked(const char *why) {
    if (!mnd || !mnd_connected) {
      written.clear();
      return;
    }
    for (auto &kv : written) {
      Rigid back;
      {
        std::lock_guard<std::mutex> g(m);
        auto it = found.find(kv.first);
        if (it == found.end()) continue;
        back = it->second;
      }
      bool ok = WriteLocked(kv.first, back);
      Emit("monado.origin_offset_restored", {FStr("origin", OriginName(kv.first)), FStr("reason", why),
                                             FBool("ok", ok)});
    }
    written.clear();
  }

  void Apply(const Transform &x) {
    std::lock_guard<std::mutex> g(mnd_m);
    if (!mnd || !mnd_connected) return;
    if (!x.active) {
      RestoreLocked("inactive");
      return;
    }
    std::vector<uint32_t> origins;
    {
      std::lock_guard<std::mutex> g2(m);
      origins = lh_origins;
    }
    Rigid want = FromMnd(ToMnd(Rigid{x.q, x.t}));
    double now = Now();
    for (uint32_t o : origins) {
      auto w = written.find(o);
      bool force = w == written.end();
      if (!force) {
        mnd_pose_t p;
        if (mnd->TrackingOriginOffset(o, &p) == MND_SUCCESS) {
          Rigid live = FromMnd(p);
          if (Moved(live, w->second, kChangedMoveM, kChangedTurnDeg)) {
            force = true;
            AddWarning("origin_offset_changed");
            auto e = changed_event.find(o);
            if (e == changed_event.end() || now - e->second >= kChangedEventEveryS) {
              changed_event[o] = now;
              Emit("monado.origin_offset_changed",
                   {FStr("origin", OriginName(o)), FNum("moved_mm", norm(live.p - w->second.p) * 1000, 1),
                    FNum("turned_deg", QuatDeg(Normalized(live.q), Normalized(w->second.q)), 2)});
            }
          }
        }
      }
      if (!force && !Moved(want, w->second, kWriteMoveM, kWriteTurnDeg)) continue;
      bool first = w == written.end();
      if (WriteLocked(o, want)) {
        written[o] = want;
        if (first) Emit("monado.origin_offset_set", {FStr("origin", OriginName(o))});
      } else if (first) {
        Emit("monado.origin_offset_failed", {FStr("origin", OriginName(o))});
      }
    }
  }
};

// ---------------------------------------------------------------------------------------------------- MonadoHost

MonadoHostOptions DefaultMonadoHostOptions(EventSink *events) {
  MonadoHostOptions o;
  o.events = events;
  auto manifest = [] {
    return FindRuntimeManifest([](const char *n) -> const char * { return getenv(n); },
                               [](const std::string &p) { return access(p.c_str(), R_OK) == 0; });
  };
  o.open_xr = [](std::string *error) { return LoadXrApi(error); };
  o.open_monado = [manifest](std::string *error) -> std::unique_ptr<MonadoApi> {
    std::string path = manifest();
    if (path.empty()) {
      if (error) *error = "no active OpenXR runtime manifest";
      return nullptr;
    }
    std::string text;
    if (!ReadFile(path, text)) {
      if (error) *error = "the runtime manifest cannot be read: " + platform::LogPath(path);
      return nullptr;
    }
    std::string lib = LibMonadoPath(path, text);
    if (lib.empty()) {
      if (error) *error = "the runtime manifest names no MND_libmonado_path: " + platform::LogPath(path);
      return nullptr;
    }
    return LoadMonadoApi(lib, error);
  };
  o.runtime_texts = [manifest] {
    std::vector<std::string> t;
    std::string path = manifest();
    if (path.empty()) return t;
    t.push_back(path);
    std::string text;
    if (ReadFile(path, text)) {
      t.push_back(RuntimeName(text));
      t.push_back(LibMonadoPath(path, text));
    }
    return t;
  };
  o.lighthousedb_path = DefaultLighthouseDbPath();
  o.openhouse_port = DefaultOpenhousePort();
  if (const char *run = getenv("XDG_RUNTIME_DIR"); run && *run) o.driver_receivers = std::string(run) + "/lhsync-receivers.json";
  std::string dir = platform::ExecutableDir();
  // Installed, the app is in the driver folder lhsync next to this program; in a build folder it is next to it itself.
  if (!dir.empty()) {
    o.app_path = dir + "/lhsync/bin/linux64/lhsync";
    if (!FileExists(o.app_path)) o.app_path = dir + "/lhsync";
  }
  o.has_display = [] {
    const char *x = getenv("DISPLAY");
    const char *w = getenv("WAYLAND_DISPLAY");
    return (x && *x) || (w && *w);
  };
  return o;
}

MonadoHost::MonadoHost(MonadoHostOptions options) : core_(std::make_shared<Core>(std::move(options))) {}

MonadoHost::~MonadoHost() { Close(); }

void MonadoHost::Open() {
  std::lock_guard<std::mutex> g(core_->life_m);
  if (core_->opened) return;
  core_->opened = true;
  std::shared_ptr<Core> c = core_;
  core_->thread = std::thread([c] { c->Loop(); });
}

void MonadoHost::Close() {
  Core &c = *core_;
  {
    std::lock_guard<std::mutex> g(c.life_m);
    c.quit.store(true);
    if (c.thread.joinable()) {
      if (c.blocking.load()) c.thread.detach();
      else c.thread.join();
    }
  }
  {
    std::lock_guard<std::mutex> g(c.sink_m);
    c.sink = nullptr;
    c.started.store(false);
  }
  if (!c.blocking.load()) {
    std::lock_guard<std::mutex> g(c.mnd_m);
    c.RestoreLocked("close");
  }
  std::lock_guard<std::mutex> g(c.events_m);
  c.closed = true;
}

bool MonadoHost::blocked() const { return core_->blocking.load(); }

bool MonadoHost::connected() const { return core_->connected.load(); }

void MonadoHost::Step(double now) { core_->Step(now); }

HmdInfo MonadoHost::Hmd() {
  if (core_->opt.open_on_first_call) Open();
  std::lock_guard<std::mutex> g(core_->m);
  return core_->hmd;
}

std::vector<HostDevice> MonadoHost::Devices() {
  if (core_->opt.open_on_first_call) Open();
  std::lock_guard<std::mutex> g(core_->m);
  return core_->devices;
}

bool MonadoHost::Start(HostPoseSink *sink, std::string *error) {
  (void)error;
  if (core_->opt.open_on_first_call) Open();
  std::lock_guard<std::mutex> g(core_->sink_m);
  core_->sink = sink;
  core_->started.store(true);
  return true;
}

void MonadoHost::Stop() {
  Core &c = *core_;
  {
    std::lock_guard<std::mutex> g(c.sink_m);
    if (!c.started.load()) return;
    c.sink = nullptr;
    c.started.store(false);
  }
  std::lock_guard<std::mutex> g(c.mnd_m);
  c.RestoreLocked("stop");
}

bool MonadoHost::Stations(StationSnapshot &out) {
  std::vector<StationPose> list;
  bool level = false;
  {
    std::lock_guard<std::mutex> g(core_->db_m);
    if (!core_->db.Read(core_->Now(), &list)) return false;
    level = core_->db.level();
  }
  out = StationSnapshot();
  out.stations = std::move(list);
  out.origin = StationOrigin::Runtime;
  out.level = level;
  return true;
}

void MonadoHost::Complete(StationSnapshot &s) {
  const OpenhouseState known = core_->openhouse.Get();
  for (StationPose &p : s.stations) {
    auto it = known.stations.find(p.serial);
    if (it == known.stations.end()) continue;
    if (p.channel == 0) p.channel = it->second.channel;
    if (p.generation == Generation::Unknown) p.generation = it->second.generation;
  }
}

void MonadoHost::Apply(const Transform &x, bool hide_unplaced) {
  (void)hide_unplaced;
  core_->Apply(x);
}

std::vector<std::string> MonadoHost::Warnings() {
  std::lock_guard<std::mutex> g(core_->m);
  return core_->warnings;
}

HostStats MonadoHost::Stats() {
  HostStats s;
  s.section = "origin";
  bool running;
  size_t origins;
  {
    std::lock_guard<std::mutex> g(core_->m);
    running = core_->session_running;
    origins = core_->lh_origins.size();
  }
  s.flags.push_back({"session", running});
  s.numbers.push_back({"poses_per_s", core_->poses_per_s.load()});
  s.numbers.push_back({"offset_writes", (double)core_->writes.load()});
  s.numbers.push_back({"origins", (double)origins});
  return s;
}

void MonadoHost::StartApp() {
  Core &c = *core_;
  if (!c.opt.start_app) return;
  if (!c.opt.has_display || !c.opt.has_display()) {
    c.Emit("monado.app_start", {FStr("result", "no_display")});
    return;
  }
  if (c.opt.app_path.empty() || !FileExists(c.opt.app_path)) {
    c.Emit("monado.app_start", {FStr("result", "missing"), FStr("path", platform::LogPath(c.opt.app_path))});
    return;
  }
  std::string err;
  // The window ends with this process; one that was already open stays.
  if (!platform::StartDetached(c.opt.app_path, {"--server", std::to_string((long long)platform::CurrentPid())}, "", nullptr, &err))
    c.Emit("monado.app_start", {FStr("result", "failed"), FStr("error", err)});
}

}  // namespace monado
}  // namespace lhsync
