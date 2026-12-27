// Service parts without threads: registry, candidate order, HMD names, activation, zip, log file, status message.
#include <filesystem>
#include <string>
#include <vector>

#include "app/pages/model.h"
#include "core/rig/registry.h"
#include "core/util/files.h"
#include "core/util/json.h"
#include "core/util/modules.h"
#include "service/activation.h"
#include "service/headset_registry.h"
#include "service/log_file.h"
#include "service/recordings.h"
#include "service/report.h"
#include "service/status_message.h"
#include "tests/unit/service/test_util.h"
#include "third_party/doctest/doctest.h"

using namespace lhsync;
using namespace lhsync::service_test;

namespace {

struct Events : EventSink {
  std::vector<std::string> lines;
  void OnEvent(const Event &e) override { lines.push_back(FormatEvent(e)); }
};

HeadsetCandidate Reply(const char *address, int port, const char *serial_id, const char *model, int index) {
  HeadsetCandidate c;
  c.address = address;
  c.port = port;
  c.id = serial_id;
  c.model = model;
  c.replied = true;
  c.reply_index = index;
  return c;
}

std::vector<std::string> Ids(const std::vector<HeadsetCandidate> &v) {
  std::vector<std::string> out;
  for (auto &c : v) out.push_back(c.id + ":" + c.picked_by);
  return out;
}

}  // namespace

TEST_CASE("registry: round trip, 8 entries, latest first") {
  std::string dir = TempDir("registry_round_trip");
  std::string path = dir + "/headsets.json";
  HeadsetRegistry r;
  Events ev;
  CHECK(r.Load(path, &ev));
  CHECK(r.entries().empty());
  for (int i = 0; i < 10; i++) {
    RegistryEntry e;
    e.id = Fmt("0000000%d", i % 10);
    e.model = "Model " + std::to_string(i);
    e.address = Fmt("192.168.0.%d", 10 + i);
    e.streamer = i % 2 ? "vrlink" : "oculus";
    e.last_used = 1000 + i;
    r.Remember(e);
  }
  r.SetChoice("vrlink", "00000009");
  REQUIRE(r.Save());
  HeadsetRegistry b;
  REQUIRE(b.Load(path, &ev));
  REQUIRE(b.entries().size() == HeadsetRegistry::kMaxEntries);
  CHECK(b.entries()[0].id == "00000009");
  CHECK(b.entries()[0].address == "192.168.0.19");
  CHECK(b.entries()[0].streamer == "vrlink");
  CHECK(b.entries()[0].last_used == 1009);
  CHECK(b.entries()[7].id == "00000002");
  CHECK(b.Choice("vrlink") == "00000009");
  CHECK(b.Choice("oculus").empty());
  b.SetChoice("vrlink", "auto");
  CHECK(b.Choice("vrlink").empty());
  CHECK(ev.lines.empty());
}

TEST_CASE("registry: remember keeps the streamer, drops another entry of the same address") {
  HeadsetRegistry r;
  r.Load("", nullptr);
  RegistryEntry a{"0000000a", "A", "192.168.0.10", "vrlink", 1};
  RegistryEntry b{"0000000b", "B", "192.168.0.11", "oculus", 2};
  r.Remember(a);
  r.Remember(b);
  RegistryEntry a2{"0000000a", "A", "192.168.0.10", "", 3};
  r.Remember(a2);
  REQUIRE(r.entries().size() == 2);
  CHECK(r.entries()[0].id == "0000000a");
  CHECK(r.entries()[0].streamer == "vrlink");
  RegistryEntry c{"0000000c", "C", "192.168.0.11", "", 4};
  r.Remember(c);
  REQUIRE(r.entries().size() == 2);
  CHECK(r.entries()[0].id == "0000000c");
  CHECK(r.entries()[1].id == "0000000a");
}

TEST_CASE("registry: an invalid file") {
  std::string dir = TempDir("registry_invalid");
  std::string path = dir + "/headsets.json";
  REQUIRE(WriteFileAtomic(path, "{\"version\":1,\n\"headsets\": [ {\"id\": \n"));
  HeadsetRegistry r;
  Events ev;
  CHECK_FALSE(r.Load(path, &ev));
  CHECK(r.entries().empty());
  REQUIRE(ev.lines.size() == 1);
  CHECK(ev.lines[0].find("file.invalid path=headsets.json line=") == 0);
  RegistryEntry e{"0000000a", "A", "192.168.0.10", "", 1};
  r.Remember(e);
  REQUIRE(r.Save());
  CHECK(FileExists(path + ".invalid"));
  HeadsetRegistry b;
  CHECK(b.Load(path, &ev));
  CHECK(b.entries().size() == 1);
}

TEST_CASE("registry: a public address is kept as <public>; a port stays") {
  HeadsetRegistry r;
  r.Load("", nullptr);
  r.Remember(RegistryEntry{"0000000a", "A", "203.0.113.7", "", 1});
  r.Remember(RegistryEntry{"0000000b", "B", "127.0.0.1:5000", "", 2});
  std::string t = r.Text();
  CHECK(t.find("203.0.113.7") == std::string::npos);
  CHECK(t.find("<public>") != std::string::npos);
  CHECK(t.find("127.0.0.1:5000") != std::string::npos);
}

TEST_CASE("candidates: each rule of the order") {
  HeadsetRegistry reg;
  reg.Load("", nullptr);
  reg.Remember(RegistryEntry{"000000d4", "M4", "192.168.0.14", "oculus", 4});
  reg.Remember(RegistryEntry{"000000d3", "M3", "192.168.0.13", "vrlink", 3});
  reg.Remember(RegistryEntry{"000000d5", "M5", "192.168.0.15", "oculus", 5});
  // Registry, latest first: d5 (oculus), d3 (vrlink), d4 (oculus).
  std::vector<HeadsetCandidate> c = {
      Reply("192.168.0.16", 47280, "000000d6", "M6", 0), Reply("192.168.0.14", 47280, "000000d4", "M4", 1),
      Reply("192.168.0.13", 47280, "000000d3", "M3", 2), Reply("192.168.0.15", 47280, "000000d5", "M5", 3),
      Reply("192.168.0.12", 47280, "000000d2", "Model Two", 4), Reply("192.168.0.11", 47280, "000000d1", "M1", 5),
      Reply("192.168.0.17", 47280, "000000d7", "M7", 6)};
  c[5].peers = {"192.168.0.2"};
  CandidateContext ctx;
  ctx.choice = "000000d7";
  ctx.local_addresses = {"127.0.0.1", "192.168.0.2"};
  ctx.hmd_model = "Model Two";
  ctx.streamer = "vrlink";
  OrderCandidates(c, reg, ctx);
  CHECK(Ids(c) == std::vector<std::string>{"000000d7:choice", "000000d1:peers", "000000d2:model", "000000d3:last_used",
                                           "000000d5:remembered", "000000d4:remembered", "000000d6:reply"});
}

TEST_CASE("candidates: two headsets of one model; the model rule needs exactly one") {
  HeadsetRegistry reg;
  reg.Load("", nullptr);
  std::vector<HeadsetCandidate> c = {Reply("192.168.0.21", 47280, "000000a1", "Model Two", 0),
                                     Reply("192.168.0.22", 47280, "000000a2", "Model Two", 1)};
  CandidateContext ctx;
  ctx.hmd_model = "Model Two";
  ctx.streamer = "vrlink";
  OrderCandidates(c, reg, ctx);
  CHECK(Ids(c) == std::vector<std::string>{"000000a1:reply", "000000a2:reply"});
  reg.Remember(RegistryEntry{"000000a2", "Model Two", "192.168.0.22", "vrlink", 9});
  OrderCandidates(c, reg, ctx);
  CHECK(Ids(c) == std::vector<std::string>{"000000a2:last_used", "000000a1:reply"});
  // A quiet headset goes last.
  ctx.quiet = {"192.168.0.22:47280"};
  OrderCandidates(c, reg, ctx);
  CHECK(Ids(c) == std::vector<std::string>{"000000a1:reply", "000000a2:last_used"});
}

TEST_CASE("candidates: a candidate without id matches its registry entry by address") {
  HeadsetRegistry reg;
  reg.Load("", nullptr);
  reg.Remember(RegistryEntry{"000000b1", "B", "127.0.0.1:5001", "vrlink", 1});
  HeadsetCandidate direct;
  direct.address = "127.0.0.1";
  direct.port = 5001;
  std::vector<HeadsetCandidate> c = {Reply("192.168.0.30", 47280, "000000b9", "", 0), direct};
  CandidateContext ctx;
  ctx.streamer = "vrlink";
  OrderCandidates(c, reg, ctx);
  CHECK(c[0].port == 5001);
  CHECK(c[0].picked_by == "last_used");
}

TEST_CASE("hmd names: manifests' hmd_names, letters and digits, longest match") {
  // Each manifest's first model with a non-empty hmd_names list matches its own first hmd_name.
  size_t count = 0;
  const HeadsetManifest *m = HeadsetManifests(&count);
  std::vector<Module> mods = BuiltinModules(m, count, "2.0.0");
  int checked = 0;
  for (size_t i = 0; i < count; i++) {
    JVal v;
    REQUIRE(JParse(m[i].json, v));
    for (const JVal &model : v.get("models")->a) {
      const JVal *names = model.get("hmd_names");
      if (!names || names->a.empty()) continue;
      std::string n = names->a[0].s;
      CHECK(ModelForHmd(mods, "Vendor " + n + " HMD") == model.get("name")->s);
      checked++;
    }
  }
  CHECK(checked > 0);
  CHECK(ModelForHmd(mods, "Meta Quest 3S") == "Quest 3S");
  CHECK(ModelForHmd(mods, "Meta Quest 3") == "Quest 3");
  CHECK(ModelForHmd(mods, "Oculus Quest Pro") == "Quest Pro");
  CHECK(ModelForHmd(mods, "SOMECAST-QUEST3S") == "Quest 3S");
  CHECK(ModelForHmd(mods, "generic_hmd").empty());
  CHECK(ModelForHmd(mods, "").empty());
}

TEST_CASE("activation: modes") {
  Activation a;
  HmdInfo none;
  CHECK(a.Update(none, true, false) == ActivationMode::NoHmd);
  HmdInfo streamed;
  streamed.present = true;
  CHECK(a.Update(streamed, false, false) == ActivationMode::Disabled);
  CHECK(a.Update(streamed, true, false) == ActivationMode::Searching);
  CHECK(a.Update(streamed, true, true) == ActivationMode::Linked);
  CHECK(a.Update(streamed, true, false) == ActivationMode::Searching);
  HmdInfo lh = streamed;
  lh.lighthouse_tracked = true;
  CHECK(a.Update(lh, true, false) == ActivationMode::LighthouseHmd);
  CHECK(a.Update(streamed, true, true) == ActivationMode::LighthouseHmd);
  CHECK(std::string(ActivationModeName(ActivationMode::LighthouseHmd)) == "lighthouse_hmd");
}

TEST_CASE("activation: app start rule") {
  CHECK(ShouldStartApp(ActivationMode::Linked, true, false));
  CHECK(ShouldStartApp(ActivationMode::Searching, false, false));
  CHECK(ShouldStartApp(ActivationMode::Searching, true, true));
  CHECK_FALSE(ShouldStartApp(ActivationMode::Searching, true, false));
  CHECK_FALSE(ShouldStartApp(ActivationMode::NoHmd, false, false));
  CHECK_FALSE(ShouldStartApp(ActivationMode::LighthouseHmd, false, false));
  CHECK_FALSE(ShouldStartApp(ActivationMode::Disabled, false, false));
}

TEST_CASE("zip: stored entries read back") {
  CHECK(Crc32("123456789", 9) == 0xCBF43926u);
  ZipWriter z;
  z.Add("a.txt", "hello");
  z.Add("dir/b.bin", std::string("\0\1\2\3", 4));
  z.Add("empty", "");
  std::string zip = z.Finish();
  std::vector<ZipEntry> e;
  REQUIRE(ReadZip(zip, &e));
  REQUIRE(e.size() == 3);
  CHECK(e[0].name == "a.txt");
  CHECK(e[0].data == "hello");
  CHECK(e[1].data == std::string("\0\1\2\3", 4));
  CHECK(e[2].data.empty());
  for (auto &x : e) CHECK(x.crc_ok);
  CHECK_FALSE(ReadZip("not a zip", &e));
}

TEST_CASE("log file: rotation at the size limit") {
  std::string dir = TempDir("log_rotation");
  {
    LogFile log(1000);
    REQUIRE(log.Open(dir));
    for (int i = 0; i < 30; i++) log.Write("test.line n=" + std::to_string(i) + " " + std::string(40, 'x'));
  }
  std::string cur, old;
  REQUIRE(ReadFile(dir + "/lhsync.log", cur));
  REQUIRE(ReadFile(dir + "/lhsync.log.old", old));
  CHECK(cur.size() <= 1000);
  CHECK(old.size() <= 1000);
  CHECK(cur.find("test.line n=29 ") != std::string::npos);
  CHECK(cur.find("test.line n=0 ") == std::string::npos);
  // Lines: "YYYY-MM-DD HH:MM:SS text".
  CHECK(cur.size() > 20);
  CHECK(cur[4] == '-');
  CHECK(cur[10] == ' ');
  CHECK(cur[13] == ':');
  // A file at the limit is rotated at Open.
  {
    LogFile log(100);
    REQUIRE(log.Open(dir));
    log.Write("after");
  }
  REQUIRE(ReadFile(dir + "/lhsync.log", cur));
  CHECK(cur.find("after") != std::string::npos);
  CHECK(cur.find("test.line") == std::string::npos);
}

TEST_CASE("status message: fields; the file form holds ids and log addresses") {
  StatusInput in;
  in.t = 12.5;
  in.state = "aligned";
  in.warnings = {"part_old"};
  in.hmd.model = "Model Two";
  in.hmd.streamer = "vrlink";
  in.link.state = LinkState::Connected;
  in.link.hello = true;
  in.link.model = "Model Two";
  in.link.id = "3e2e16ff";
  in.link.address = "203.0.113.7:5000";
  in.link.part = "1.9.0";
  in.link.picked_by = "peers";
  in.link.error_code = "driver_missing";
  in.link.error_text = "no driver";
  HeadsetCandidate c = Reply("192.168.0.20", 47280, "3e2e16ff", "Model Two", 0);
  c.picked_by = "peers";
  in.link.candidates = {c};
  StationStatus s;
  s.serial = "8a1b2c3d";
  s.generation = Generation::V2;
  s.channel = 3;
  in.engine.stations = {s};
  in.engine.head_s = 4.5;
  in.serial_of["8a1b2c3d"] = "LHB-00000001";
  in.uncalibrated = {"LHR-00000001"};
  in.lighthouse_driver = "openhouse";
  in.host_stats.section = "tap";
  in.host_stats.flags = {{"installed", true}};
  in.host_stats.numbers = {{"calls", 42}};
  JVal v;
  REQUIRE(JParse(StatusJson(in, false), v));
  CHECK(v.get("type")->s == "status");
  CHECK(v.get("state")->s == "aligned");
  CHECK(v.get("warnings")->a[0].s == "part_old");
  CHECK(v.get("headset")->get("id")->s == "3e2e16ff");
  CHECK(v.get("headset")->get("picked_by")->s == "peers");
  CHECK(v.get("headset")->get("candidates")->a[0].get("address")->s == "192.168.0.20");
  CHECK(v.get("link")->get("state")->s == "connected");
  CHECK(v.get("link")->get("head_s")->n == 4.5);
  CHECK(v.get("link")->get("error")->get("code")->s == "driver_missing");
  CHECK(v.get("lighthouse")->get("driver")->s == "openhouse");
  CHECK(v.get("stations")->a[0].get("serial")->s == "LHB-00000001");
  CHECK(v.get("stations")->a[0].get("generation")->n == 2);
  CHECK(v.get("stations")->a[0].get("channel")->n == 3);
  CHECK(v.get("level")->get("uncalibrated")->a[0].s == "LHR-00000001");
  CHECK(v.get("tap")->get("installed")->b);
  CHECK(v.get("tap")->get("calls")->n == 42);
  for (const char *k : {"hmd", "alignment", "timing", "recording", "settings"}) CHECK(v.get(k) != nullptr);
  std::string file = StatusJson(in, true);
  CHECK(file.find("LHB-00000001") == std::string::npos);
  CHECK(file.find("LHR-00000001") == std::string::npos);
  CHECK(file.find("203.0.113.7") == std::string::npos);
  CHECK(file.find("<public>:5000") != std::string::npos);
  CHECK(file.find("8a1b2c3d") != std::string::npos);
}

TEST_CASE("status message: the page shows no number the engine does not have") {
  StatusInput in;
  StationStatus unseen, seen;
  unseen.serial = "8a1b2c3d";
  seen.serial = "9b2c3d4e";
  seen.seen_s = 0.2;
  in.engine.stations = {unseen, seen};
  auto page = [&] {
    JVal v;
    REQUIRE(JParse(StatusJson(in, false), v));
    return pages::ParseStatus(v);
  };
  // No camera frame, no clock round trip, no alignment.
  pages::StatusModel m = page();
  REQUIRE(m.stations.size() == 2);
  CHECK_FALSE(pages::Has(m.stations[0].seen_s));
  CHECK(m.stations[1].seen_s == doctest::Approx(0.2));
  CHECK_FALSE(pages::Has(m.stations[1].distance_m));
  CHECK_FALSE(pages::Has(m.frame_age_s));
  CHECK_FALSE(pages::Has(m.rtt_ms));
  CHECK_FALSE(pages::Has(m.median_deg));
  CHECK_FALSE(pages::Has(m.since_s));

  in.engine.has = true;
  in.engine.frame_age_s = 0;
  in.engine.rtt_ms = 3.5;
  in.engine.median_deg = 0;
  in.engine.since_s = 0;
  in.engine.stations[1].distance_m = 2.4;
  m = page();
  CHECK(m.stations[1].distance_m == doctest::Approx(2.4));
  CHECK(m.frame_age_s == 0);
  CHECK(m.rtt_ms == doctest::Approx(3.5));
  CHECK(m.median_deg == 0);
  CHECK(m.since_s == 0);
}

TEST_CASE("recordings: the oldest give way by count and by size, the newest stays") {
  const uint64_t gb = 1ull << 30;
  CHECK(RecordingsToDrop({}) == 0);
  CHECK(RecordingsToDrop({gb, gb, gb}) == 0);
  // Ten in the folder with the new one: nine stay.
  CHECK(RecordingsToDrop(std::vector<uint64_t>(9, gb / 4)) == 0);
  CHECK(RecordingsToDrop(std::vector<uint64_t>(10, gb / 4)) == 1);
  CHECK(RecordingsToDrop(std::vector<uint64_t>(13, gb / 4)) == 4);
  // The ones left hold 8 GiB or less together.
  CHECK(RecordingsToDrop({4 * gb, 4 * gb}) == 0);
  CHECK(RecordingsToDrop({4 * gb, 4 * gb, 1}) == 1);
  CHECK(RecordingsToDrop({gb, 5 * gb, 2 * gb, 2 * gb}) == 2);
  // The newest stays at any size.
  CHECK(RecordingsToDrop({20 * gb}) == 0);
  CHECK(RecordingsToDrop({gb, gb, 20 * gb}) == 2);
  CHECK(RecordingsToDrop({1, 2, 3}, 2, 100) == 2);
  CHECK(RecordingsToDrop({60, 50, 40}, 10, 100) == 1);
}
