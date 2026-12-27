// Service tests with a FakeHost and a FakeHeadset on loopback, a temp data folder and an own endpoint per test.
#include <atomic>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <memory>
#include <set>
#include <thread>

#include "core/util/device_id.h"
#include "service/headset_link.h"
#include "service/report.h"
#include "service/service.h"
#include "tests/unit/service/test_util.h"
#include "third_party/doctest/doctest.h"
#include "tools/fake_host/fake_host.h"
#include "tools/fake_room/room_writer.h"
#include "tools/fake_headset/fake_headset.h"

using namespace lhsync;
using namespace lhsync::service_test;
using fake_host::FakeHost;
using fakeheadset::FakeHeadset;
using fakeheadset::FakeHeadsetConfig;

namespace {

std::string QuestPayload() {
  std::string text;
  REQUIRE(ReadFile(std::string(LHSYNC_SOURCE_DIR) + "/headsets/quest/tests/payload.json", text));
  return text;
}

fake_host::Script Streamed(const std::string &streamer = "vrlink") {
  fake_host::Script s;
  s.hmd.present = true;
  s.hmd.model = "Test HMD";
  s.hmd.serial = "HMD-TEST-1";
  s.hmd.streamer = streamer;
  return s;
}

StationPose Station(const char *serial, double x, int channel, Generation g) {
  StationPose p;
  p.serial = serial;
  p.p = V3{x, 2.2, -1.5};
  p.channel = channel;
  p.generation = g;
  return p;
}

ServiceOptions Options(const std::string &dir, const std::string &endpoint, int udp_port) {
  ServiceOptions o;
  o.data_dir = dir;
  o.endpoint_name = endpoint;
  o.discovery_targets = {"127.0.0.1:" + std::to_string(udp_port)};
  o.link_udp_port = udp_port;
  o.openhouse_room = false;
  o.builtin_imu = false;
  o.link_reply_window_s = 0.3;
  o.host_start_retry_s = 0.5;
  return o;
}

// Sends F lines (camera 0, no spots) to a headset every 50 ms while running.
struct FrameFeed {
  FakeHeadset &h;
  std::atomic<bool> run{true};
  std::thread th;
  explicit FrameFeed(FakeHeadset &headset) : h(headset) {
    th = std::thread([this] {
      unsigned seq = 0;
      while (run) {
        long long t_us = (long long)((platform::MonotonicSeconds() + 1000.0) * 1e6);
        h.Send(Fmt("F 0 %u %lld 100 0", ++seq, t_us));
        platform::SleepMs(50);
      }
    });
  }
  ~FrameFeed() {
    run = false;
    th.join();
  }
};

void CheckNoPrivateText(const std::string &dir) {
  std::vector<std::string> found = FilesHolding(dir, PrivateNeedles());
  for (const std::string &f : found) INFO(f);
  CHECK(found.empty());
}

// Starts a headset; returns its UDP port.
int StartHeadset(FakeHeadset &h, const std::string &serial = kHeadsetSerial, const std::string &payload = "",
                 const std::string &model = "Model Two") {
  FakeHeadsetConfig c;
  c.serial = serial;
  c.model = model;
  c.payload = payload;
  c.part = "2.0.0";
  std::string err;
  REQUIRE_MESSAGE(h.Start(c, &err), err);
  return h.udp_port();
}

}  // namespace

TEST_CASE("service: no HMD: no network use, no app, no host start") {
  std::string dir = TempDir("no_hmd"), ep = Endpoint("no_hmd");
  FakeHeadset hs;
  int udp = StartHeadset(hs);
  fake_host::Script s;
  FakeHost host(s);
  Service svc(host, Options(dir, ep, udp));
  std::string err;
  REQUIRE(svc.Start(&err));
  Client c;
  REQUIRE(c.Connect(ep));
  REQUIRE(c.WaitState("no_hmd", 5));
  c.Pump(1.5);
  CHECK(c.hello.get("protocol")->n == 1);
  CHECK(c.hello.get("host")->s == "fake");
  CHECK(c.hello.get("version")->s.size() >= 5);
  CHECK(c.hello.get("data_dir")->s == dir);
  CHECK(hs.discovery_requests() == 0);
  CHECK(hs.connections() == 0);
  CHECK(host.start_calls() == 0);
  CHECK(host.start_apps() == 0);
  CHECK(host.stations_calls() == 0);
  CHECK(host.apply_count() == 0);
  c.Close();
  svc.Stop();
  CheckNoPrivateText(dir);
}

TEST_CASE("service: lighthouse HMD: nothing searched, started or opened for the session") {
  std::string dir = TempDir("lighthouse_hmd"), ep = Endpoint("lighthouse_hmd");
  FakeHeadset hs;
  int udp = StartHeadset(hs);
  fake_host::Script s = Streamed("lighthouse");
  s.hmd.lighthouse_tracked = true;
  FakeHost host(s);
  Service svc(host, Options(dir, ep, udp));
  std::string err;
  REQUIRE(svc.Start(&err));
  Client c;
  REQUIRE(c.Connect(ep));
  REQUIRE(c.WaitState("lighthouse_hmd", 5));
  host.SetHmd(Streamed().hmd);
  c.Pump(2.0);
  CHECK(c.State() == "lighthouse_hmd");
  CHECK(hs.discovery_requests() == 0);
  CHECK(host.start_calls() == 0);
  CHECK(host.start_apps() == 0);
  CHECK(host.stations_calls() == 0);
  CHECK(host.apply_count() == 0);
  svc.Stop();
}

TEST_CASE("service: disabled, then enabled by set: search and link") {
  std::string dir = TempDir("disabled"), ep = Endpoint("disabled");
  REQUIRE(WriteFileAtomic(dir + "/settings.json", "{\"version\":1,\"enabled\":false}"));
  FakeHeadset hs;
  int udp = StartHeadset(hs);
  FakeHost host(Streamed());
  Service svc(host, Options(dir, ep, udp));
  std::string err;
  REQUIRE(svc.Start(&err));
  Client c;
  REQUIRE(c.Connect(ep));
  REQUIRE(c.WaitState("disabled", 5));
  c.Pump(1.0);
  CHECK(hs.discovery_requests() == 0);
  CHECK(ReplyOk(c.Command("set", "\"key\":\"enabled\",\"value\":true")));
  CHECK(c.WaitFor([&] { return hs.connections() > 0; }, 10));
  CHECK(c.WaitState("no_cameras", 10));
  CHECK(host.starts() == 1);
  svc.Stop();
}

TEST_CASE("service: session: hello, rig, frames, round trips, an E line with a code") {
  std::string dir = TempDir("session"), ep = Endpoint("session");
  FakeHeadset hs;
  int udp = StartHeadset(hs, kHeadsetSerial, QuestPayload());
  FakeHost host(Streamed());
  Service svc(host, Options(dir, ep, udp));
  std::string err;
  REQUIRE(svc.Start(&err));
  Client c;
  REQUIRE(c.Connect(ep));
  REQUIRE(c.WaitFor([&] { return c.HasEvent("link.hello"); }, 10));
  const JVal *hello = c.Event("link.hello");
  CHECK(hello->get("fields")->get("id")->s == DeviceId(kHeadsetSerial));
  CHECK(hello->get("fields")->get("model")->s == "Model Two");
  CHECK(c.WaitFor([&] { return host.starts() == 1; }, 5));
  {
    FrameFeed feed(hs);
    bool linked_ok = c.WaitFor(
        [&] {
          const JVal *l = c.status.get("link");
          return l && l->get("camera_fps")->n > 5 && l->get("rtt_ms")->n > 0;
        },
        10);
    INFO(JWrite(c.status));
    REQUIRE(linked_ok);
    CHECK(c.State() == "no_stations");
    const JVal *h = c.status.get("headset");
    CHECK(h->get("id")->s == DeviceId(kHeadsetSerial));
    CHECK(h->get("model")->s == "Model Two");
    CHECK(h->get("part")->s == "2.0.0");
    CHECK(h->get("address")->s == "127.0.0.1:" + std::to_string(hs.tcp_port()));
    CHECK(h->get("picked_by")->s == "reply");
    CHECK(c.status.get("link")->get("state")->s == "connected");
    CHECK(hs.pings() > 0);
    CHECK(host.apply_count() > 0);
    CHECK(host.applies().back().hide);
    CHECK_FALSE(host.applies().back().x.active);
  }
  // A fault of the part, sent again at each of its tries: the state until its next frame.
  hs.Send("I lhsight ready");
  hs.Send("E driver_missing the frame driver is not running");
  REQUIRE(c.WaitState("part_error", 5));
  const JVal *e = c.status.get("link")->get("error");
  REQUIRE(e != nullptr);
  CHECK(e->get("code")->s == "driver_missing");
  CHECK(e->get("text")->s == "the frame driver is not running");
  CHECK(c.WaitFor([&] { return c.HasEvent("headset.error") && c.HasEvent("headset.info"); }, 5));
  hs.Send("E driver_missing the frame driver is not running");
  c.Pump(0.5);
  CHECK(c.State() == "part_error");
  CHECK_FALSE(c.HasEvent("headset.error_ended"));
  {
    FrameFeed feed(hs);
    REQUIRE(c.WaitState("no_stations", 5));
    CHECK(c.status.get("link")->get("error") == nullptr);
    REQUIRE(c.WaitFor([&] { return c.HasEvent("headset.error_ended"); }, 5));
    CHECK(c.Event("headset.error_ended")->get("fields")->get("code")->s == "driver_missing");
  }
  CHECK(host.start_calls() == 1);
  svc.Stop();
  CHECK(host.stops() == 1);
  CheckNoPrivateText(dir);
}

TEST_CASE("service: a part's fault ends when its camera reader starts") {
  auto error_code = [](Client &c) {
    const JVal *l = c.status.get("link");
    const JVal *e = l ? l->get("error") : nullptr;
    return e ? e->get("code")->s : std::string();
  };

  SUBCASE("without a frame: no camera frames is the state") {
    std::string dir = TempDir("fault_reader"), ep = Endpoint("fault_reader");
    FakeHeadset hs;
    int udp = StartHeadset(hs, kHeadsetSerial, QuestPayload());
    FakeHost host(Streamed());
    Service svc(host, Options(dir, ep, udp));
    std::string err;
    REQUIRE(svc.Start(&err));
    Client c;
    REQUIRE(c.Connect(ep));
    REQUIRE(c.WaitState("no_cameras", 10));
    hs.Send("E steamvr_down the runtime of the headset is not running");
    REQUIRE(c.WaitState("part_error", 5));
    hs.Send("I lhsight ready");  // another info line: the fault stays
    c.Pump(0.5);
    CHECK(c.State() == "part_error");
    hs.Send("I lhsyncd: lhsight started");
    REQUIRE(c.WaitState("no_cameras", 5));
    CHECK(error_code(c) == "");
    REQUIRE(c.WaitFor([&] { return c.HasEvent("headset.error_ended"); }, 5));
    CHECK(c.Event("headset.error_ended")->get("fields")->get("code")->s == "steamvr_down");
    svc.Stop();
  }

  SUBCASE("with a calibration payload not used: that error is shown again") {
    std::string dir = TempDir("fault_rig"), ep = Endpoint("fault_rig");
    FakeHeadset hs;
    int udp = StartHeadset(hs, kHeadsetSerial, "{}");
    FakeHost host(Streamed());
    Service svc(host, Options(dir, ep, udp));
    std::string err;
    REQUIRE(svc.Start(&err));
    Client c;
    REQUIRE(c.Connect(ep));
    REQUIRE(c.WaitFor([&] { return error_code(c) == "rig_rejected"; }, 10));
    hs.Send("E steamvr_down the runtime of the headset is not running");
    REQUIRE(c.WaitFor([&] { return error_code(c) == "steamvr_down"; }, 5));
    {
      FrameFeed feed(hs);
      REQUIRE(c.WaitFor([&] { return error_code(c) == "rig_rejected"; }, 5));
    }
    CHECK(c.State() == "part_error");
    svc.Stop();
  }
}

// true once the status holds the warning.
bool WaitWarning(Client &c, const char *code, double timeout_s) {
  return c.WaitFor(
      [&] {
        const JVal *w = c.status.get("warnings");
        if (!w) return false;
        for (const JVal &x : w->a)
          if (x.s == code) return true;
        return false;
      },
      timeout_s);
}

TEST_CASE("service: a QuestLHSync 1.x part (no part=) gives part_old with its module version") {
  std::string dir = TempDir("part_1x"), ep = Endpoint("part_1x");
  FakeHeadset hs;
  FakeHeadsetConfig cfg;
  cfg.serial = kHeadsetSerial;
  cfg.model = "Quest Pro";  // a model of a built-in module; a 1.x part sends no codename
  cfg.module = "v1.26";
  std::string err;
  REQUIRE_MESSAGE(hs.Start(cfg, &err), err);
  FakeHost host(Streamed());
  Service svc(host, Options(dir, ep, hs.udp_port()));
  REQUIRE(svc.Start(&err));
  Client c;
  REQUIRE(c.Connect(ep));
  bool warned = WaitWarning(c, "part_old", 10);
  INFO(JWrite(c.status));
  REQUIRE(warned);
  CHECK(c.status.get("headset")->get("part")->s == "1.26");
  CHECK(c.status.get("headset")->get("ships")->s == c.hello.get("version")->s);
  svc.Stop();
}

TEST_CASE("service: a module of the data folder's modules folder: its version, its HMD names, a faulty folder") {
  std::string dir = TempDir("modules"), ep = Endpoint("modules");
  namespace fs = std::filesystem;
  fs::path mod = fs::u8path(dir) / "modules" / "example";
  fs::create_directories(mod);
  std::ofstream(mod / "headset.json", std::ios::binary)
      << R"({"id": "example", "version": "0.3.1",
             "models": [{"name": "Example One", "codenames": ["exone"], "hmd_names": ["examplehmd"]}],
             "install": {"method": "adb_root_module", "file": "part.zip", "module_id": "example_part"}})";
  std::ofstream(mod / "part.zip", std::ios::binary) << "x";
  fs::create_directories(fs::u8path(dir) / "modules" / "draft");
  std::ofstream(fs::u8path(dir) / "modules" / "draft" / "headset.json", std::ios::binary) << R"({"id": "draft"})";

  FakeHeadset hs;
  FakeHeadsetConfig cfg;
  cfg.serial = kHeadsetSerial;
  cfg.model = "Example One";
  cfg.codename = "exone_b";
  cfg.part = "0.3.0";
  std::string err;
  REQUIRE_MESSAGE(hs.Start(cfg, &err), err);
  fake_host::Script script = Streamed();
  script.hmd.model = "Vendor ExampleHMD";
  FakeHost host(script);
  Service svc(host, Options(dir, ep, hs.udp_port()));
  REQUIRE(svc.Start(&err));
  Client c;
  REQUIRE(c.Connect(ep));
  bool warned = WaitWarning(c, "part_old", 10);
  INFO(JWrite(c.status));
  REQUIRE(warned);
  const JVal *h = c.status.get("headset");
  CHECK(h->get("part")->s == "0.3.0");
  CHECK(h->get("ships")->s == "0.3.1");
  CHECK(h->get("picked_by")->s == "model");  // the module's hmd_names name the host's HMD
  svc.Stop();
  std::string log;
  REQUIRE(ReadFile(dir + "/lhsync.log", log));
  CHECK(log.find("module.invalid folder=draft reason=\"headset.json has no version\"") != std::string::npos);

  // A part of the module's version raises no warning.
  std::string dir2 = TempDir("modules_same"), ep2 = Endpoint("modules_same");
  fs::create_directories(fs::u8path(dir2) / "modules");
  fs::copy(mod, fs::u8path(dir2) / "modules" / "example", fs::copy_options::recursive);
  FakeHeadset hs2;
  cfg.part = "0.3.1";
  REQUIRE_MESSAGE(hs2.Start(cfg, &err), err);
  FakeHost host2(script);
  Service svc2(host2, Options(dir2, ep2, hs2.udp_port()));
  REQUIRE(svc2.Start(&err));
  Client c2;
  REQUIRE(c2.Connect(ep2));
  REQUIRE(c2.WaitFor([&] { return c2.HasEvent("link.hello"); }, 10));
  CHECK_FALSE(WaitWarning(c2, "part_old", 1.5));
  CHECK(c2.status.get("headset")->get("ships")->s == "0.3.1");
  svc2.Stop();
}

TEST_CASE("service: a headset part LHSync does not install is never old") {
  std::string dir = TempDir("other_part"), ep = Endpoint("other_part");
  FakeHeadset hs;
  FakeHeadsetConfig cfg;
  cfg.serial = kHeadsetSerial;
  cfg.model = "Other Headset";  // in no module
  cfg.part = "0.0.1";
  std::string err;
  REQUIRE_MESSAGE(hs.Start(cfg, &err), err);
  FakeHost host(Streamed());
  Service svc(host, Options(dir, ep, hs.udp_port()));
  REQUIRE(svc.Start(&err));
  Client c;
  REQUIRE(c.Connect(ep));
  REQUIRE(c.WaitFor([&] { return c.HasEvent("link.hello"); }, 10));
  CHECK_FALSE(WaitWarning(c, "part_old", 1.5));
  CHECK(c.status.get("headset")->get("part")->s == "0.0.1");
  CHECK(c.status.get("headset")->get("ships")->s == "");
  svc.Stop();
}

TEST_CASE("service: the status names the chosen headset at once, connected or not") {
  std::string dir = TempDir("choice"), ep = Endpoint("choice");
  FakeHeadset hs;
  int udp = StartHeadset(hs);
  FakeHost host(Streamed());
  Service svc(host, Options(dir, ep, udp));
  std::string err;
  REQUIRE(svc.Start(&err));
  Client c;
  REQUIRE(c.Connect(ep));
  const std::string id = DeviceId(kHeadsetSerial);
  auto choice = [&] {
    const JVal *h = c.status.get("headset");
    const JVal *v = h ? h->get("choice") : nullptr;
    return v ? v->s : std::string("-");
  };
  REQUIRE(c.WaitFor([&] { return c.HasEvent("link.hello"); }, 10));
  CHECK(choice() == "");
  CHECK(ReplyOk(c.Command("choose_headset", "\"headset\":\"" + id + "\"")));
  CHECK(c.WaitFor([&] { return choice() == id; }, 3));
  CHECK(ReplyOk(c.Command("choose_headset", "\"headset\":\"0badf00d\"")));  // one that is off: the link drops
  CHECK(c.WaitFor([&] { return choice() == "0badf00d"; }, 3));
  CHECK(ReplyOk(c.Command("choose_headset", "\"headset\":\"auto\"")));
  CHECK(c.WaitFor([&] { return choice() == ""; }, 3));
  svc.Stop();
}

TEST_CASE("service: link loss and a new search; Host::Start once per session") {
  std::string dir = TempDir("link_loss"), ep = Endpoint("link_loss");
  FakeHeadset hs;
  int udp = StartHeadset(hs, kHeadsetSerial, QuestPayload());
  FakeHost host(Streamed());
  Service svc(host, Options(dir, ep, udp));
  std::string err;
  REQUIRE(svc.Start(&err));
  Client c;
  REQUIRE(c.Connect(ep));
  REQUIRE(c.WaitState("no_cameras", 10));
  hs.Drop();
  REQUIRE(c.WaitFor([&] { return c.HasEvent("link.ended"); }, 5));
  CHECK(c.WaitFor([&] { return hs.connections() == 2; }, 10));
  CHECK(c.WaitState("no_cameras", 10));
  CHECK(host.start_calls() == 1);
  svc.Stop();
}

TEST_CASE("service: a headset without camera frames gives way to another candidate (shortened times)") {
  std::string dir = TempDir("quiet"), ep = Endpoint("quiet");
  FakeHeadset a, b;
  int ua = StartHeadset(a, kHeadsetSerial, QuestPayload());
  int ub = StartHeadset(b, kHeadsetSerial2, QuestPayload());
  // a was last used with the streamer: it comes first.
  std::string reg = "{\"version\":1,\"headsets\":[{\"id\":\"" + DeviceId(kHeadsetSerial) +
                    "\",\"model\":\"Model Two\",\"address\":\"127.0.0.1:" + std::to_string(a.tcp_port()) +
                    "\",\"streamer\":\"vrlink\",\"last_used\":1}],\"choice\":{}}";
  REQUIRE(WriteFileAtomic(dir + "/headsets.json", reg));
  FakeHost host(Streamed());
  ServiceOptions o = Options(dir, ep, ua);
  o.discovery_targets.push_back("127.0.0.1:" + std::to_string(ub));
  o.link_quiet_s = 1.5;
  o.link_quiet_again_s = 30;
  Service svc(host, o);
  std::string err;
  REQUIRE(svc.Start(&err));
  Client c;
  REQUIRE(c.Connect(ep));
  FrameFeed feed(b);
  REQUIRE(c.WaitFor([&] { return a.connections() == 1; }, 10));
  REQUIRE(c.WaitFor([&] { return c.HasEvent("link.no_frames"); }, 10));
  REQUIRE(c.WaitFor([&] { return b.connections() == 1; }, 10));
  REQUIRE(c.WaitFor(
      [&] {
        const JVal *h = c.status.get("headset");
        return h && h->get("id")->s == DeviceId(kHeadsetSerial2);
      },
      5));
  c.Pump(3.0);
  CHECK(b.connected());
  // The next round tries b first: a gave way.
  b.Drop();
  REQUIRE(c.WaitFor([&] { return b.connections() == 2; }, 10));
  CHECK(a.connections() == 1);
  svc.Stop();
  CheckNoPrivateText(dir);
}

namespace {

struct ToggleSource : StationSource {
  std::atomic<bool> present{false};
  const char *name() const override { return "toggle"; }
  bool Read(double, StationSnapshot &out) override {
    if (!present) return false;
    out = StationSnapshot();
    out.origin = StationOrigin::Other;
    out.held = true;
    out.stations = {Station("LHB-00000001", 1, 0, Generation::Unknown),
                    Station("LHB-00000002", -1, 0, Generation::Unknown)};
    return true;
  }
};

const JVal *StationEntry(const JVal &status, const std::string &serial) {
  const JVal *st = status.get("stations");
  if (!st) return nullptr;
  for (const JVal &e : st->a)
    if (e.get("serial") && e.get("serial")->s == serial) return &e;
  return nullptr;
}

std::string Driver(const Client &c) {
  const JVal *l = c.status.get("lighthouse");
  return l ? l->get("driver")->s : "";
}

}  // namespace

TEST_CASE("service: station source order; channel and generation from the host's list") {
  std::string dir = TempDir("stations"), ep = Endpoint("stations");
  FakeHeadset hs;
  int udp = StartHeadset(hs);
  fake_host::Script s = Streamed();
  fake_host::StationStep step;
  step.stations = {Station("LHB-00000001", 1.1, 1, Generation::V2), Station("LHB-00000002", -1.1, 2, Generation::V2)};
  s.stations.push_back(step);
  FakeHost host(s);
  ServiceOptions o = Options(dir, ep, udp);
  o.openhouse_room = true;
  o.openhouse_mapping = "lhsync-test-room-" + ep;
  Service svc(host, o);
  auto src = std::make_unique<ToggleSource>();
  ToggleSource *toggle = src.get();
  svc.AddStationSource(std::move(src));
  std::string err;
  REQUIRE(svc.Start(&err));
  Client c;
  REQUIRE(c.Connect(ep));
  REQUIRE(c.WaitFor([&] { return Driver(c) == "fake" && StationEntry(c.status, "LHB-00000001"); }, 10));
  CHECK(StationEntry(c.status, "LHB-00000002")->get("channel")->n == 2);

  toggle->present = true;
  REQUIRE(c.WaitFor([&] { return Driver(c) == "toggle"; }, 5));
  c.Pump(0.5);
  const JVal *e1 = StationEntry(c.status, "LHB-00000001");
  REQUIRE(e1 != nullptr);
  CHECK(e1->get("channel")->n == 1);
  CHECK(e1->get("generation")->n == 2);

  {
    fake_room::RoomWriter room;
    REQUIRE_MESSAGE(room.Create(o.openhouse_mapping, &err), err);
    fake_room::ScriptStep rs;
    rs.room = "room-a";
    fake_room::ScriptStation a, b;
    a.serial = "LHB-00000001";
    a.p[0] = 1;
    b.serial = "LHB-00000002";
    b.p[0] = -1;
    rs.stations = {a, b};
    std::atomic<bool> beat{true};
    std::thread beater([&] {
      while (beat) {
        room.Write(fake_room::RoomOf(rs, platform::MonotonicSeconds(), (int64_t)platform::CurrentPid()));
        platform::SleepMs(100);
      }
    });
    bool oh = c.WaitFor([&] { return Driver(c) == "openhouse"; }, 5);
    c.Pump(0.5);
    beat = false;
    beater.join();
    CHECK(oh);
    const JVal *e = StationEntry(c.status, "LHB-00000002");
    if (e) CHECK(e->get("channel")->n == 2);
  }
  CHECK(c.WaitFor([&] { return Driver(c) == "toggle"; }, 6));
  int changes = 0;
  for (const JVal &e : c.events)
    if (e.get("code")->s == "stations.source") changes++;
  CHECK(changes == 4);
  svc.Stop();
  CheckNoPrivateText(dir);
}

TEST_CASE("service: a station OpenHouse is still placing counts as settling, a missing one as no stations") {
  std::string dir = TempDir("placing"), ep = Endpoint("placing");
  FakeHeadset hs;
  int udp = StartHeadset(hs, kHeadsetSerial, QuestPayload());
  FakeHost host(Streamed());
  ServiceOptions o = Options(dir, ep, udp);
  o.openhouse_room = true;
  o.openhouse_mapping = "lhsync-test-room-" + ep;
  Service svc(host, o);
  std::string err;
  REQUIRE(svc.Start(&err));
  Client c;
  REQUIRE(c.Connect(ep));
  fake_room::RoomWriter room;
  REQUIRE_MESSAGE(room.Create(o.openhouse_mapping, &err), err);
  fake_room::ScriptStep step;
  step.room = "room-a";
  step.settled = 1;
  step.stations.resize(2);
  step.stations[0].serial = "LHB-00000001";
  step.stations[1].serial = "LHB-00000002";
  step.stations[1].p[0] = 4;
  std::atomic<double> sigma{0.08};  // m, of the second station; < 0: not seen
  std::atomic<bool> beat{true};
  std::thread beater([&] {
    while (beat) {
      step.stations[1].sigma = std::max(0.0, sigma.load());
      step.stations[1].visible = sigma >= 0;
      room.Write(fake_room::RoomOf(step, platform::MonotonicSeconds(), (int64_t)platform::CurrentPid()));
      platform::SleepMs(50);
    }
  });
  {
    FrameFeed feed(hs);
    CHECK(c.WaitState("settling", 10));
    CHECK(c.status.get("lighthouse")->get("stations_listed")->n == 1);
    sigma = -1;
    CHECK(c.WaitState("no_stations", 5));
    sigma = 0.002;
    CHECK(c.WaitState("acquiring", 10));
    CHECK(c.status.get("lighthouse")->get("stations_listed")->n == 2);
  }
  beat = false;
  beater.join();
  svc.Stop();
}

TEST_CASE("service: update_headset asks a part that updates itself; its update lines reach the status") {
  std::string dir = TempDir("update"), ep = Endpoint("update");
  FakeHeadset hs;
  FakeHeadsetConfig cfg;
  cfg.serial = kHeadsetSerial;
  cfg.model = "Model Two";
  cfg.part = "2.0.0";
  cfg.update = true;
  std::string err;
  REQUIRE_MESSAGE(hs.Start(cfg, &err), err);
  FakeHost host(Streamed());
  Service svc(host, Options(dir, ep, hs.udp_port()));
  REQUIRE(svc.Start(&err));
  Client c;
  REQUIRE(c.Connect(ep));
  auto headset = [&](const char *key) { return c.status.get("headset")->get(key); };
  REQUIRE(c.WaitFor([&] { return c.status.get("headset") && headset("updatable")->b; }, 10));
  CHECK(headset("update")->s.empty());
  CHECK(ReplyOk(c.Command("update_headset")));
  CHECK(c.WaitFor([&] { return hs.update_requests() == 1 && c.HasEvent("headset.update_requested"); }, 3));
  hs.Send("I update: downloading LHSync 2.1.0 (installed: 2.0.0)");
  CHECK(c.WaitFor([&] { return headset("update")->s == "downloading LHSync 2.1.0 (installed: 2.0.0)"; }, 3));
  hs.Send("I lhsight ready");
  hs.Send("W update failed: SHA256SUMS of v2.1.0 lists no LHSync-frame.tar.gz");
  CHECK(c.WaitFor(
      [&] { return headset("update")->s == "update failed: SHA256SUMS of v2.1.0 lists no LHSync-frame.tar.gz"; }, 3));
  CHECK(hs.update_requests() == 1);
  svc.Stop();
}

TEST_CASE("service: every command and its reply; set for each key") {
  std::string dir = TempDir("commands"), ep = Endpoint("commands");
  FakeHeadset hs;
  int udp = StartHeadset(hs, kHeadsetSerial, QuestPayload());
  FakeHost host(Streamed());
  Service svc(host, Options(dir, ep, udp));
  std::string err;
  REQUIRE(svc.Start(&err));
  Client c;
  REQUIRE(c.Connect(ep));
  REQUIRE(c.WaitState("no_cameras", 10));

  JVal r = c.Command("pause", "\"on\":true");
  CHECK(ReplyOk(r));
  CHECK(r.get("error")->s.empty());
  CHECK(c.WaitState("paused", 3));
  CHECK(c.status.get("alignment")->get("paused")->b);
  CHECK(ReplyOk(c.Command("pause", "\"on\":false")));
  CHECK(c.WaitState("no_cameras", 3));
  CHECK_FALSE(ReplyOk(c.Command("pause")));
  CHECK(ReplyOk(c.Command("realign")));
  CHECK(ReplyOk(c.Command("reset_room")));

  CHECK(ReplyOk(c.Command("record", "\"on\":true")));
  CHECK(c.WaitFor([&] { return c.status.get("recording")->get("on")->b; }, 3));
  CHECK(c.status.get("recording")->get("path")->s.find("recordings") != std::string::npos);
  CHECK(ReplyOk(c.Command("record", "\"on\":false")));
  CHECK(c.WaitFor([&] { return !c.status.get("recording")->get("on")->b; }, 3));
  int recs = 0;
  for (auto &e : fs::directory_iterator(dir + "/recordings"))
    if (e.path().extension() == ".lhrec") recs++;
  CHECK(recs == 1);

  CHECK(ReplyOk(c.Command("save_report")));
  CHECK(c.WaitFor([&] { return c.HasEvent("report.saved"); }, 3));

  std::string id = DeviceId(kHeadsetSerial);
  CHECK(ReplyOk(c.Command("choose_headset", "\"headset\":\"" + id + "\"")));
  CHECK(ReplyOk(c.Command("choose_headset", "\"id\":\"auto\"")));
  CHECK_FALSE(ReplyOk(c.Command("choose_headset", "\"headset\":\"LHB-00000001\"")));
  JVal no_update = c.Command("update_headset");
  CHECK_FALSE(ReplyOk(no_update));
  CHECK(no_update.get("error")->s == "the headset part does not update itself");
  CHECK(hs.update_requests() == 0);
  JVal unknown = c.Command("fly");
  CHECK_FALSE(ReplyOk(unknown));
  CHECK(unknown.get("error")->s == "unknown command fly");

  struct KeyCase {
    const char *key;
    const char *value;
    const char *bad;
  };
  const KeyCase keys[] = {{"level_with_imu", "false", "1"},      {"hide_unplaced", "false", "\"no\""},
                          {"record_sessions", "false", "null"},   {"show_window_on_start", "false", "[]"},
                          {"check_updates", "false", "{}"},       {"hosts", "[\"192.168.0.77\"]", "\"192.168.0.77\""},
                          {"enabled", "true", "0"},              {"controller_relay", "false", "\"on\""}};
  for (const KeyCase &k : keys) {
    INFO(k.key);
    CHECK(ReplyOk(c.Command("set", std::string("\"key\":\"") + k.key + "\",\"value\":" + k.value)));
    CHECK_FALSE(ReplyOk(c.Command("set", std::string("\"key\":\"") + k.key + "\",\"value\":" + k.bad)));
  }
  JVal bad = c.Command("set", "\"key\":\"color\",\"value\":true");
  CHECK_FALSE(ReplyOk(bad));
  CHECK_FALSE(bad.get("error")->s.empty());
  c.Pump(0.6);
  const JVal *st = c.status.get("settings");
  REQUIRE(st != nullptr);
  CHECK_FALSE(st->get("level_with_imu")->b);
  CHECK_FALSE(st->get("hide_unplaced")->b);
  CHECK_FALSE(st->get("check_updates")->b);
  CHECK(st->get("hosts")->a.size() == 1);
  std::string text;
  REQUIRE(ReadFile(dir + "/settings.json", text));
  JVal file;
  REQUIRE(JParse(text, file));
  CHECK_FALSE(file.get("show_window_on_start")->b);
  CHECK(file.get("hosts")->a[0].s == "192.168.0.77");
  // hide_unplaced false: Apply calls carry hide false.
  CHECK(c.WaitFor([&] { return !host.applies().back().hide; }, 2));
  svc.Stop();
  CheckNoPrivateText(dir);
}

TEST_CASE("service: save_report writes a zip whose entries read back") {
  std::string dir = TempDir("report"), ep = Endpoint("report");
  FakeHeadset hs;
  int udp = StartHeadset(hs, kHeadsetSerial, QuestPayload());
  fake_host::Script s = Streamed();
  fake_host::StationStep step;
  step.stations = {Station("LHB-00000001", 1, 1, Generation::V2), Station("LHB-00000002", -1, 2, Generation::V2)};
  s.stations.push_back(step);
  s.head.path = "circle";
  fake_host::DeviceScript d;
  d.device.id = 4;
  d.device.serial = "LHR-00000001";
  d.device.receiver = "LHR-00000009";
  d.pose.path = "still";
  d.pose.center = V3{0.2, 1.0, 0.1};
  d.pose.rate_hz = 20;
  s.devices.push_back(d);
  FakeHost host(s);
  Service svc(host, Options(dir, ep, udp));
  std::string err;
  REQUIRE(svc.Start(&err));
  Client c;
  REQUIRE(c.Connect(ep));
  FrameFeed feed(hs);
  REQUIRE(c.WaitState("acquiring", 10));
  c.Pump(1.0);
  REQUIRE(ReplyOk(c.Command("save_report")));
  const JVal *ev = nullptr;
  REQUIRE(c.WaitFor([&] { return (ev = c.Event("report.saved")) != nullptr; }, 3));
  std::string zip_path;
  for (auto &e : fs::directory_iterator(dir + "/reports"))
    if (e.path().extension() == ".zip") zip_path = e.path().string();
  REQUIRE_FALSE(zip_path.empty());
  CHECK(fs::path(zip_path).filename().string().rfind("LHSync-report-", 0) == 0);
  CHECK(ev->get("fields")->get("path")->s.find("LHSync-report-") != std::string::npos);
  std::string zip;
  REQUIRE(ReadFile(zip_path, zip));
  std::vector<ZipEntry> entries;
  REQUIRE(ReadZip(zip, &entries));
  std::set<std::string> names;
  for (const ZipEntry &e : entries) {
    INFO(e.name);
    names.insert(e.name);
    CHECK(e.crc_ok);
    CHECK_FALSE(e.data.empty());
  }
  for (const char *n : {"recording.lhrec", "lhsync.log", "settings.json", "status.json", "versions.json"}) {
    INFO(n);
    CHECK(names.count(n) == 1);
  }
  for (const ZipEntry &e : entries) {
    if (e.name == "recording.lhrec") {
      CHECK(e.data.rfind("LHSYNC-RECORDING 2", 0) == 0);
      CHECK(e.data.find(" F 0 ") != std::string::npos);
      CHECK(e.data.find(" " + DeviceId("LHB-00000001") + " ") != std::string::npos);
    }
    if (e.name == "status.json" || e.name == "versions.json" || e.name == "settings.json") {
      JVal v;
      CHECK(JParse(e.data, v));
    }
  }
  svc.Stop();
  CheckNoPrivateText(dir);
}

TEST_CASE("service: a client 1 MiB behind is disconnected; a reading client stays") {
  std::string dir = TempDir("behind"), ep = Endpoint("behind");
  FakeHeadset hs;
  int udp = StartHeadset(hs);
  FakeHost host(Streamed());
  Service svc(host, Options(dir, ep, udp));
  std::string err;
  REQUIRE(svc.Start(&err));
  Client active, lazy;
  REQUIRE(active.Connect(ep));
  REQUIRE(lazy.Connect(ep));
  REQUIRE(active.WaitState("no_cameras", 10));
  std::string text(10000, 'x');
  std::atomic<bool> pumping{true};
  std::thread sender([&] {
    // 250 lines of 10 kB in 1.25 s: a reading client keeps up, the lazy one passes 1 MiB queued.
    for (int i = 0; i < 250; i++) {
      hs.Send("I " + text);
      platform::SleepMs(5);
    }
    pumping = false;
  });
  while (pumping) active.Pump(0.05);
  sender.join();
  active.Pump(1.0);
  CHECK_FALSE(active.closed);
  size_t big = 0;
  for (const JVal &e : active.events)
    if (e.get("code")->s == "headset.info") big++;
  CHECK(big == 250);
  // The lazy client reads what was queued before the drop, then the end of the connection.
  CHECK(lazy.WaitFor([&] { return lazy.closed; }, 20));
  size_t lazy_big = 0;
  for (const JVal &e : lazy.events)
    if (e.get("code")->s == "headset.info") lazy_big++;
  CHECK(lazy_big < 250);
  active.Pump(0.5);
  CHECK_FALSE(active.closed);
  svc.Stop();
}

TEST_CASE("service: a second service of the same user") {
  std::string dir = TempDir("second_a"), dir2 = TempDir("second_b"), ep = Endpoint("second");
  FakeHost host1(fake_host::Script{}), host2(Streamed());
  Service s1(host1, Options(dir, ep, 9));
  std::string err;
  REQUIRE(s1.Start(&err));
  Service s2(host2, Options(dir2, ep, 9));
  REQUIRE(s2.Start(&err));
  platform::SleepMs(1500);
  std::string log;
  REQUIRE(ReadFile(dir2 + "/lhsync.log", log));
  CHECK(log.find("service.already_running") != std::string::npos);
  CHECK(host2.start_calls() == 0);
  CHECK(host2.start_apps() == 0);
  CHECK(host2.stations_calls() == 0);
  Client c;
  REQUIRE(c.Connect(ep));
  REQUIRE(c.WaitState("no_hmd", 5));
  c.Close();
  // The first ends (SteamVR started while lhsync-monado was still ending): the second takes its place.
  s1.Stop();
  Client c2;
  REQUIRE(c2.Connect(ep, 5));
  CHECK(c2.WaitFor([&] { return c2.State() == "searching"; }, 5));
  s2.Stop();
  REQUIRE(ReadFile(dir2 + "/lhsync.log", log));
  CHECK(log.find("service.started") != std::string::npos);
  CHECK(log.find("service.stopped") != std::string::npos);
}

TEST_CASE("service: one that waits for the endpoint ends at once") {
  std::string dir = TempDir("waiting_a"), dir2 = TempDir("waiting_b"), ep = Endpoint("waiting");
  FakeHost host1(fake_host::Script{}), host2(fake_host::Script{});
  Service s1(host1, Options(dir, ep, 9)), s2(host2, Options(dir2, ep, 9));
  std::string err;
  REQUIRE(s1.Start(&err));
  REQUIRE(s2.Start(&err));
  double t = platform::MonotonicSeconds();
  s2.Stop();
  CHECK(platform::MonotonicSeconds() - t < 0.5);
  s1.Stop();
}

TEST_CASE("service: a failed Host::Start is an event and is called again") {
  std::string dir = TempDir("start_retry"), ep = Endpoint("start_retry");
  FakeHeadset hs;
  int udp = StartHeadset(hs);
  fake_host::Script s = Streamed();
  s.start_failures = 2;
  FakeHost host(s);
  Service svc(host, Options(dir, ep, udp));
  std::string err;
  REQUIRE(svc.Start(&err));
  Client c;
  REQUIRE(c.Connect(ep));
  REQUIRE(c.WaitFor([&] { return host.starts() == 1; }, 10));
  CHECK(host.start_calls() == 3);
  CHECK(c.HasEvent("host.start_failed"));
  CHECK(c.Event("host.start_failed")->get("fields")->get("error")->s == "start refused");
  svc.Stop();
}

TEST_CASE("service: an event a host passes to events() reaches the control clients and the log file") {
  std::string dir = TempDir("host_events"), ep = Endpoint("host_events");
  fake_host::Script s;
  FakeHost host(s);
  Service svc(host, Options(dir, ep, 1));
  REQUIRE(svc.events() != nullptr);
  // Before Start: no log file, no client; the call returns.
  svc.events()->OnEvent(Event{0, "fakehost.early", {FInt("n", 1)}});
  std::string err;
  REQUIRE(svc.Start(&err));
  Client c;
  REQUIRE(c.Connect(ep));
  REQUIRE(c.WaitFor([&] { return c.statuses >= 1; }, 5));  // the server holds the client
  svc.events()->OnEvent(Event{0, "fakehost.note", {FStr("what", "tap"), FInt("n", 2)}});
  REQUIRE(c.WaitFor([&] { return c.HasEvent("fakehost.note"); }, 5));
  CHECK(c.Event("fakehost.note")->get("fields")->get("what")->s == "tap");
  CHECK_FALSE(c.HasEvent("fakehost.early"));
  svc.Stop();
  svc.events()->OnEvent(Event{0, "fakehost.late", {}});
  std::string log;
  REQUIRE(ReadFile(JoinPath(dir, "lhsync.log"), log));
  CHECK(log.find("fakehost.note what=tap n=2") != std::string::npos);
  CHECK(log.find("fakehost.early") == std::string::npos);
  CHECK(log.find("fakehost.late") == std::string::npos);
}

TEST_CASE("service: app start rule") {
  SUBCASE("searching, nothing remembered: started") {
    std::string dir = TempDir("app_none"), ep = Endpoint("app_none");
    FakeHost host(Streamed());
    Service svc(host, Options(dir, ep, 9));
    std::string err;
    REQUIRE(svc.Start(&err));
    Client c;
    REQUIRE(c.Connect(ep));
    CHECK(c.WaitFor([&] { return host.start_apps() == 1; }, 5));
    c.Pump(1.0);
    CHECK(host.start_apps() == 1);
    svc.Stop();
  }
  SUBCASE("remembered with another streamer: started at the link") {
    std::string dir = TempDir("app_other"), ep = Endpoint("app_other");
    REQUIRE(WriteFileAtomic(dir + "/headsets.json",
                            "{\"version\":1,\"headsets\":[{\"id\":\"0000abcd\",\"model\":\"M\",\"address\":"
                            "\"127.0.0.1:9\",\"streamer\":\"oculus\",\"last_used\":1}],\"choice\":{}}"));
    FakeHeadset hs;
    FakeHeadsetConfig cfg;
    cfg.answer_discovery = false;
    std::string err;
    REQUIRE(hs.Start(cfg, &err));
    FakeHost host(Streamed());
    Service svc(host, Options(dir, ep, hs.udp_port()));
    REQUIRE(svc.Start(&err));
    Client c;
    REQUIRE(c.Connect(ep));
    REQUIRE(c.WaitState("searching", 5));
    c.Pump(2.0);
    CHECK(host.start_apps() == 0);
    CHECK(ReplyOk(c.Command("set", "\"key\":\"hosts\",\"value\":[\"127.0.0.1:" + std::to_string(hs.tcp_port()) + "\"]")));
    CHECK(c.WaitFor([&] { return host.start_apps() == 1; }, 10));
    CHECK(hs.connections() >= 1);
    svc.Stop();
  }
  SUBCASE("remembered with this streamer: started while searching") {
    std::string dir = TempDir("app_same"), ep = Endpoint("app_same");
    REQUIRE(WriteFileAtomic(dir + "/headsets.json",
                            "{\"version\":1,\"headsets\":[{\"id\":\"0000abcd\",\"model\":\"M\",\"address\":"
                            "\"127.0.0.1:9\",\"streamer\":\"vrlink\",\"last_used\":1}],\"choice\":{}}"));
    FakeHost host(Streamed());
    Service svc(host, Options(dir, ep, 9));
    std::string err;
    REQUIRE(svc.Start(&err));
    Client c;
    REQUIRE(c.Connect(ep));
    CHECK(c.WaitFor([&] { return host.start_apps() == 1; }, 5));
    CHECK(c.WaitState("searching", 2));
    svc.Stop();
  }
}

TEST_CASE("service: no_part after the fast search period with nothing remembered") {
  std::string dir = TempDir("no_part"), ep = Endpoint("no_part");
  FakeHost host(Streamed());
  ServiceOptions o = Options(dir, ep, 9);
  o.search_fast_for_s = 1.0;
  Service svc(host, o);
  std::string err;
  REQUIRE(svc.Start(&err));
  Client c;
  REQUIRE(c.Connect(ep));
  CHECK(c.WaitFor(
      [&] {
        const JVal *w = c.status.get("warnings");
        if (!w) return false;
        for (const JVal &x : w->a)
          if (x.s == "no_part") return true;
        return false;
      },
      6));
  svc.Stop();
}

namespace {

struct Samples : HeadSampleSource {
  std::atomic<int> mode{-1};  // -1 absent, 0 no samples, 1 one sample per read
  int Read(HeadSample *out, int max) override {
    if (mode < 0) return -1;
    if (mode == 0 || max < 1) return 0;
    out[0].headset_s = platform::MonotonicSeconds() + 1000.0 - 0.005;
    out[0].p = V3{0, 1.6, 0};
    return 1;
  }
};

// Head positions of the P lines of a recording, rounded to whole metres.
std::set<int> HeadXs(const std::string &rec) {
  std::set<int> xs;
  for (const std::string &line : Split(rec, '\n')) {
    // "<pc_ns> P <qw> <qx> <qy> <qz> <x> <y> <z>" or "<pc_ns> P 0 <r00> <r01> <r02> <x> ...": x is field 4.
    size_t p = line.find(" P ");
    if (p == std::string::npos || p > 24) continue;
    std::vector<std::string> f = Split(line.substr(p + 3), ' ');
    if (f.size() >= 7) xs.insert((int)std::lround(atof(f[4].c_str())));
  }
  return xs;
}

void EmitFor(FakeHost &host, double s, double x) {
  double until = platform::MonotonicSeconds() + s;
  while (platform::MonotonicSeconds() < until) {
    host.EmitHeadPose(platform::MonotonicSeconds(), Quat(), V3{x, 1.6, 0});
    platform::SleepMs(10);
  }
}

}  // namespace

TEST_CASE("service: head sample source rules") {
  std::string dir = TempDir("head_samples"), ep = Endpoint("head_samples");
  FakeHeadset hs;
  int udp = StartHeadset(hs, kHeadsetSerial, QuestPayload());
  FakeHost host(Streamed());
  Samples samples;
  Service svc(host, Options(dir, ep, udp));
  svc.SetHeadSampleSource(&samples);
  std::string err;
  REQUIRE(svc.Start(&err));
  Client c;
  REQUIRE(c.Connect(ep));
  REQUIRE(c.WaitFor([&] { return host.started(); }, 10));
  c.Pump(3.0);  // clock round trips
  samples.mode = 1;
  EmitFor(host, 0.5, 1);   // samples taken: host poses skipped
  samples.mode = 0;
  EmitFor(host, 0.05, 2);  // no sample, within 0.1 s of the last taken one: skipped
  platform::SleepMs(200);
  EmitFor(host, 0.3, 3);   // no sample for over 0.1 s: host poses used
  samples.mode = -1;
  EmitFor(host, 0.3, 4);   // source absent: host poses used
  REQUIRE(ReplyOk(c.Command("save_report")));
  std::string zip_path;
  for (auto &e : fs::directory_iterator(dir + "/reports"))
    if (e.path().extension() == ".zip") zip_path = e.path().string();
  std::string zip;
  REQUIRE(ReadFile(zip_path, zip));
  std::vector<ZipEntry> entries;
  REQUIRE(ReadZip(zip, &entries));
  std::string rec;
  for (const ZipEntry &e : entries)
    if (e.name == "recording.lhrec") rec = e.data;
  std::set<int> xs = HeadXs(rec);
  CHECK(xs.count(1) == 0);
  CHECK(xs.count(2) == 0);
  CHECK(xs.count(3) == 1);
  CHECK(xs.count(4) == 1);
  svc.Stop();
}

namespace {

struct FakeImuSource : ImuSource {
  std::string key;
  std::atomic<bool> started{false};
  std::string Key() const override { return key; }
  bool Start(ImuSink *) override { return started = true; }
  void Stop() override { started = false; }
  bool Done() const override { return false; }
  int64_t Samples() const override { return 0; }
};

struct FakeProvider : ImuProvider {
  std::atomic<int> opens{0};
  std::string SourceFor(const HostDevice &d) override { return d.receiver; }
  std::unique_ptr<ImuSource> Open(const std::string &key) override {
    opens++;
    auto s = std::make_unique<FakeImuSource>();
    s->key = key;
    return s;
  }
  bool Calibration(const std::string &serial, const std::string &, ImuCalibration *out) override {
    if (serial != "LHR-00000002") return false;
    *out = ImuCalibration();
    return true;
  }
};

}  // namespace

TEST_CASE("service: IMU providers; level.uncalibrated; device ids in every file") {
  std::string dir = TempDir("imu"), ep = Endpoint("imu");
  FakeHeadset hs;
  int udp = StartHeadset(hs, kHeadsetSerial, QuestPayload());
  fake_host::Script s = Streamed();
  fake_host::DeviceScript d1, d2;
  d1.device = HostDevice{5, "LHR-00000001", "LHR-00000008"};
  d2.device = HostDevice{6, "LHR-00000002", "OHDG-00000001/3"};
  d1.pose.path = d2.pose.path = "still";
  s.devices = {d1, d2};
  fake_host::StationStep step;
  step.stations = {Station("LHB-00000001", 1, 1, Generation::V2), Station("LHB-00000002", -1, 2, Generation::V2)};
  s.stations.push_back(step);
  FakeHost host(s);
  Service svc(host, Options(dir, ep, udp));
  auto prov = std::make_unique<FakeProvider>();
  FakeProvider *p = prov.get();
  svc.AddImuProvider(std::move(prov));
  std::string err;
  REQUIRE(svc.Start(&err));
  Client c;
  REQUIRE(c.Connect(ep));
  FrameFeed feed(hs);
  REQUIRE(c.WaitFor(
      [&] {
        const JVal *l = c.status.get("level");
        return l && l->get("uncalibrated") && l->get("uncalibrated")->a.size() == 1;
      },
      10));
  CHECK(c.status.get("level")->get("uncalibrated")->a[0].s == "LHR-00000001");
  CHECK(c.WaitFor([&] { return c.HasEvent("imu.opened"); }, 5));
  CHECK(p->opens >= 1);
  CHECK(c.Event("imu.opened")->get("fields")->get("source")->s == DeviceId("OHDG-00000001/3"));
  // Two stations and no level yet, with an IMU source open: no level_none warning.
  CHECK(c.status.get("level")->get("source")->s == "none");
  CHECK_FALSE(WaitWarning(c, "level_none", 1.0));
  CHECK(ReplyOk(c.Command("record", "\"on\":true")));
  c.Pump(1.0);
  CHECK(ReplyOk(c.Command("save_report")));
  svc.Stop();
  CheckNoPrivateText(dir);
}

TEST_CASE("service: level_none with two stations and no IMU source") {
  std::string dir = TempDir("level_none"), ep = Endpoint("level_none");
  FakeHeadset hs;
  int udp = StartHeadset(hs, kHeadsetSerial, QuestPayload());
  fake_host::Script s = Streamed();
  fake_host::StationStep step;
  step.stations = {Station("LHB-00000001", 1, 1, Generation::V2), Station("LHB-00000002", -1, 2, Generation::V2)};
  s.stations.push_back(step);
  FakeHost host(s);
  Service svc(host, Options(dir, ep, udp));
  std::string err;
  REQUIRE(svc.Start(&err));
  Client c;
  REQUIRE(c.Connect(ep));
  FrameFeed feed(hs);
  bool warned = WaitWarning(c, "level_none", 10);
  INFO(JWrite(c.status));
  CHECK(warned);
  svc.Stop();
}

TEST_CASE("service: no level_none where the room is level by itself") {
  std::string dir = TempDir("room_level"), ep = Endpoint("room_level");
  FakeHeadset hs;
  int udp = StartHeadset(hs, kHeadsetSerial, QuestPayload());
  fake_host::Script s = Streamed();
  fake_host::StationStep step;
  step.stations = {Station("LHB-00000001", 1, 1, Generation::V2), Station("LHB-00000002", -1, 2, Generation::V2)};
  step.level = true;
  s.stations.push_back(step);
  FakeHost host(s);
  Service svc(host, Options(dir, ep, udp));
  std::string err;
  REQUIRE(svc.Start(&err));
  Client c;
  REQUIRE(c.Connect(ep));
  FrameFeed feed(hs);
  // (it comes within a second in the test above)
  CHECK_FALSE(WaitWarning(c, "level_none", 5));
  CHECK(c.status.get("stations"));
  svc.Stop();
}

// ---------------------------------------------------------------------------------------------------- controller relay

namespace {

const char kRelayNonce[] = "a0a1a2a3a4a5a6a7a8a9aaabacadaeaf";
const char kRelayKeyHex[] = "000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f";
const char kOtherKeyHex[] = "ff0102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f";

// Starts a headset whose hello carries `input`; with input 1 it checks relay lines against key_hex.
int StartRelayHeadset(FakeHeadset &h, int input, const std::string &key_hex) {
  FakeHeadsetConfig c;
  c.serial = kHeadsetSerial;
  c.model = "Model Two";
  c.part = "2.0.0";
  c.input = input;
  if (input == 1) c.nonce = kRelayNonce;
  c.relay_key = key_hex;
  std::string err;
  REQUIRE_MESSAGE(h.Start(c, &err), err);
  return h.udp_port();
}

std::string RelayPart(const Client &c) {
  const JVal *r = c.status.get("relay");
  const JVal *p = r ? r->get("part") : nullptr;
  return p ? p->s : "";
}

bool RelayCapture(const Client &c) {
  const JVal *r = c.status.get("relay");
  const JVal *p = r ? r->get("capture") : nullptr;
  return p && p->b;
}

void WriteRelaySettings(const std::string &dir, bool on, const char *key_hex) {
  REQUIRE(WriteFileAtomic(dir + "/settings.json",
                          std::string("{\"version\":1,\"controller_relay\":") + (on ? "true" : "false") + "}"));
  if (key_hex) REQUIRE(WriteFileAtomic(dir + "/relay.key", std::string(key_hex) + "\n"));
}

}  // namespace

TEST_CASE("service: controller relay off: no capture, no key file, no relay hello") {
  std::string dir = TempDir("relay_off"), ep = Endpoint("relay_off");
  FakeHeadset hs;
  int udp = StartRelayHeadset(hs, 1, kRelayKeyHex);
  FakeHost host(Streamed());
  Service svc(host, Options(dir, ep, udp));
  std::string err;
  REQUIRE(svc.Start(&err));
  Client c;
  REQUIRE(c.Connect(ep));
  REQUIRE(c.WaitFor([&] { return RelayPart(c) == "offered"; }, 10));
  c.Pump(1.0);
  CHECK(RelayPart(c) == "offered");
  CHECK_FALSE(RelayCapture(c));
  CHECK(c.status.get("relay")->get("hands")->n == 0);
  CHECK_FALSE(c.status.get("settings")->get("controller_relay")->b);
  CHECK(host.capture_starts() == 0);
  CHECK(host.capture_ends() == 0);
  CHECK(hs.relay_lines().empty());
  CHECK(hs.relay_refused() == 0);
  CHECK_FALSE(FileExists(dir + "/relay.key"));
  CHECK_FALSE(c.HasEvent("relay.capture"));
  CHECK_FALSE(c.HasEvent("relay.key"));
  svc.Stop();
  CheckNoPrivateText(dir);
}

TEST_CASE("service: controller relay on: capture from the start, relay hello, the key in no other file") {
  std::string dir = TempDir("relay_on"), ep = Endpoint("relay_on");
  WriteRelaySettings(dir, true, kRelayKeyHex);
  FakeHeadset hs;
  int udp = StartRelayHeadset(hs, 1, kRelayKeyHex);
  FakeHost host(Streamed());
  Service svc(host, Options(dir, ep, udp));
  std::string err;
  REQUIRE(svc.Start(&err));
  CHECK(host.capture_starts() == 1);  // before a headset is found
  CHECK(host.capture());
  Client c;
  REQUIRE(c.Connect(ep));
  REQUIRE(c.WaitFor([&] { return RelayPart(c) == "ready"; }, 10));
  CHECK(RelayCapture(c));
  CHECK(c.status.get("relay")->get("error")->s.empty());
  CHECK(c.status.get("settings")->get("controller_relay")->b);
  CHECK(c.WaitFor([&] { return c.HasEvent("link.relay"); }, 10));  // goes out after the status
  CHECK(hs.relay_lines() == std::vector<std::string>{"K"});
  CHECK(host.capture_starts() == 1);
  CHECK(host.capture_ends() == 0);

  // Off by set: the capture ends. On again: it starts again.
  CHECK(ReplyOk(c.Command("set", "\"key\":\"controller_relay\",\"value\":false")));
  REQUIRE(c.WaitFor([&] { return host.capture_ends() == 1 && !RelayCapture(c); }, 5));
  CHECK_FALSE(host.capture());
  CHECK(ReplyOk(c.Command("set", "\"key\":\"controller_relay\",\"value\":true")));
  REQUIRE(c.WaitFor([&] { return host.capture_starts() == 2 && RelayCapture(c); }, 5));

  CHECK(ReplyOk(c.Command("save_report")));
  svc.Stop();
  CHECK_FALSE(host.capture());
  CHECK(host.capture_ends() == 2);
  CheckNoPrivateText(dir);
  // The key is in relay.key and in no other file: not in the log, the settings or the report.
  std::vector<std::string> holding = FilesHolding(dir, {kRelayKeyHex});
  REQUIRE(holding.size() == 1);
  CHECK(holding[0] == std::string("relay.key: ") + kRelayKeyHex);
}

TEST_CASE("service: controller relay: the capture ends for a part that takes no relay lines of this PC") {
  std::string err;
  SUBCASE("a part without a relay key") {
    std::string dir = TempDir("relay_no_key"), ep = Endpoint("relay_no_key");
    WriteRelaySettings(dir, true, kRelayKeyHex);
    FakeHeadset hs;
    int udp = StartRelayHeadset(hs, 0, "");
    FakeHost host(Streamed());
    Service svc(host, Options(dir, ep, udp));
    REQUIRE(svc.Start(&err));
    CHECK(host.capture_starts() == 1);
    Client c;
    REQUIRE(c.Connect(ep));
    REQUIRE(c.WaitFor([&] { return RelayPart(c) == "no_key" && !RelayCapture(c); }, 10));
    CHECK(host.capture_ends() == 1);
    CHECK(hs.relay_lines().empty());
    CHECK(hs.relay_refused() == 0);
    svc.Stop();
  }
  SUBCASE("a part with another PC's key") {
    std::string dir = TempDir("relay_other_key"), ep = Endpoint("relay_other_key");
    WriteRelaySettings(dir, true, kRelayKeyHex);
    FakeHeadset hs;
    int udp = StartRelayHeadset(hs, 1, kOtherKeyHex);
    FakeHost host(Streamed());
    Service svc(host, Options(dir, ep, udp));
    REQUIRE(svc.Start(&err));
    Client c;
    REQUIRE(c.Connect(ep));
    REQUIRE(c.WaitFor([&] { return RelayPart(c) == "refused" && !RelayCapture(c); }, 15));
    CHECK(host.capture_ends() == 1);
    CHECK(hs.relay_refused() == kRelayTries);
    CHECK(hs.relay_lines().empty());
    svc.Stop();
  }
  SUBCASE("a part without the relay") {
    std::string dir = TempDir("relay_none"), ep = Endpoint("relay_none");
    WriteRelaySettings(dir, true, kRelayKeyHex);
    FakeHeadset hs;
    int udp = StartRelayHeadset(hs, -1, "");
    FakeHost host(Streamed());
    Service svc(host, Options(dir, ep, udp));
    REQUIRE(svc.Start(&err));
    Client c;
    REQUIRE(c.Connect(ep));
    REQUIRE(c.WaitFor([&] { return c.HasEvent("link.hello") && host.capture_ends() == 1; }, 10));
    c.Pump(0.5);
    CHECK(RelayPart(c) == "none");
    CHECK_FALSE(RelayCapture(c));
    CHECK(host.capture_starts() == 1);
    CHECK(hs.relay_lines().empty());
    svc.Stop();
  }
  SUBCASE("LHSync switched off: no capture until it is switched on") {
    std::string dir = TempDir("relay_disabled"), ep = Endpoint("relay_disabled");
    REQUIRE(WriteFileAtomic(dir + "/settings.json", "{\"version\":1,\"enabled\":false,\"controller_relay\":true}"));
    REQUIRE(WriteFileAtomic(dir + "/relay.key", kRelayKeyHex));
    FakeHeadset hs;
    int udp = StartRelayHeadset(hs, 1, kRelayKeyHex);
    FakeHost host(Streamed());
    Service svc(host, Options(dir, ep, udp));
    REQUIRE(svc.Start(&err));
    CHECK(host.capture_starts() == 0);
    Client c;
    REQUIRE(c.Connect(ep));
    REQUIRE(c.WaitState("disabled", 5));
    c.Pump(0.5);
    CHECK(host.capture_starts() == 0);
    CHECK(ReplyOk(c.Command("set", "\"key\":\"enabled\",\"value\":true")));
    REQUIRE(c.WaitFor([&] { return RelayPart(c) == "ready" && RelayCapture(c); }, 10));
    CHECK(host.capture_starts() == 1);
    CHECK(ReplyOk(c.Command("set", "\"key\":\"enabled\",\"value\":false")));
    REQUIRE(c.WaitFor([&] { return host.capture_ends() == 1 && !RelayCapture(c); }, 5));
    svc.Stop();
  }
  SUBCASE("a lighthouse-tracked HMD") {
    std::string dir = TempDir("relay_lighthouse"), ep = Endpoint("relay_lighthouse");
    WriteRelaySettings(dir, true, kRelayKeyHex);
    FakeHeadset hs;
    int udp = StartRelayHeadset(hs, 1, kRelayKeyHex);
    fake_host::Script s = Streamed("lighthouse");
    s.hmd.lighthouse_tracked = true;
    FakeHost host(s);
    Service svc(host, Options(dir, ep, udp));
    REQUIRE(svc.Start(&err));
    Client c;
    REQUIRE(c.Connect(ep));
    REQUIRE(c.WaitState("lighthouse_hmd", 5));
    REQUIRE(c.WaitFor([&] { return host.capture_ends() == 1; }, 5));
    c.Pump(1.0);
    CHECK_FALSE(host.capture());
    CHECK(host.capture_starts() == 1);
    CHECK(hs.connections() == 0);
    svc.Stop();
  }
}

TEST_CASE("service: controller relay switched on in a session: the key file, the capture, the relay hello") {
  std::string err;
  SUBCASE("this PC's key is the part's key") {
    std::string dir = TempDir("relay_set"), ep = Endpoint("relay_set");
    WriteRelaySettings(dir, false, kRelayKeyHex);
    FakeHeadset hs;
    int udp = StartRelayHeadset(hs, 1, kRelayKeyHex);
    FakeHost host(Streamed());
    Service svc(host, Options(dir, ep, udp));
    REQUIRE(svc.Start(&err));
    Client c;
    REQUIRE(c.Connect(ep));
    REQUIRE(c.WaitFor([&] { return RelayPart(c) == "offered"; }, 10));
    CHECK(host.capture_starts() == 0);
    CHECK(hs.relay_lines().empty());
    CHECK(ReplyOk(c.Command("set", "\"key\":\"controller_relay\",\"value\":true")));
    REQUIRE(c.WaitFor([&] { return RelayPart(c) == "ready" && RelayCapture(c); }, 5));
    CHECK(host.capture_starts() == 1);
    CHECK(hs.relay_lines() == std::vector<std::string>{"K"});
    std::string text;
    REQUIRE(ReadFile(dir + "/settings.json", text));
    CHECK(text.find("\"controller_relay\":true") != std::string::npos);
    svc.Stop();
  }
  SUBCASE("no key file: a new key is written; the part holds another one") {
    std::string dir = TempDir("relay_new_key"), ep = Endpoint("relay_new_key");
    FakeHeadset hs;
    int udp = StartRelayHeadset(hs, 1, kRelayKeyHex);
    FakeHost host(Streamed());
    Service svc(host, Options(dir, ep, udp));
    REQUIRE(svc.Start(&err));
    Client c;
    REQUIRE(c.Connect(ep));
    REQUIRE(c.WaitFor([&] { return RelayPart(c) == "offered"; }, 10));
    CHECK_FALSE(FileExists(dir + "/relay.key"));
    CHECK(ReplyOk(c.Command("set", "\"key\":\"controller_relay\",\"value\":true")));
    REQUIRE(c.WaitFor([&] { return RelayPart(c) == "refused"; }, 10));
    std::string text;
    REQUIRE(ReadFile(dir + "/relay.key", text));
    CHECK(text.size() == 65);
    CHECK(text.find_first_not_of("0123456789abcdef\n") == std::string::npos);
    CHECK(text.substr(0, 64) != kRelayKeyHex);
    CHECK(c.HasEvent("relay.key"));
    CHECK(hs.relay_refused() == kRelayTries);
    REQUIRE(c.WaitFor([&] { return !RelayCapture(c); }, 5));
    svc.Stop();
    // The key is in no event, log line or status.
    std::vector<std::string> holding = FilesHolding(dir, {text.substr(0, 64)});
    REQUIRE(holding.size() == 1);
    CHECK(holding[0].rfind("relay.key: ", 0) == 0);
  }
}

TEST_CASE("service: controller relay: a capture the host refuses is in the status and is tried again") {
  std::string dir = TempDir("relay_refused_capture"), ep = Endpoint("relay_refused_capture");
  WriteRelaySettings(dir, true, kRelayKeyHex);
  FakeHeadset hs;
  int udp = StartRelayHeadset(hs, 1, kRelayKeyHex);
  FakeHost host(Streamed());
  host.SetCaptureError("no interface");
  Service svc(host, Options(dir, ep, udp));
  std::string err;
  REQUIRE(svc.Start(&err));
  CHECK(host.capture_starts() == 0);
  Client c;
  REQUIRE(c.Connect(ep));
  REQUIRE(c.WaitFor([&] { return RelayPart(c) == "ready"; }, 10));
  CHECK_FALSE(RelayCapture(c));
  CHECK(c.status.get("relay")->get("error")->s == "no interface");
  host.SetCaptureError("");
  REQUIRE(c.WaitFor([&] { return RelayCapture(c); }, 5));
  CHECK(c.status.get("relay")->get("error")->s.empty());
  CHECK(host.capture_starts() == 1);
  svc.Stop();
}
