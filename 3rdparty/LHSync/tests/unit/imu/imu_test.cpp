#include <atomic>
#include <cctype>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <random>
#include <string>
#include <thread>
#include <vector>

#include "core/gravity/imu.h"
#include "platform/clock.h"
#include "service/imu/imu_provider.h"
#include "service/imu/receiver_report.h"
#include "service/imu/valve_receiver.h"
#include "third_party/doctest/doctest.h"

using namespace lhsync;

namespace {

// One packet at r[off]: tick bits 31..8 in t0 t1 ts, IMU flag set when imu.
void Packet(std::vector<uint8_t> &r, size_t off, uint32_t tick, const int16_t acc[3], const int16_t gyro[3],
            uint8_t size = 15, bool imu = true) {
  if (r.size() < off + 3 + size - 1) r.resize(off + 3 + size - 1, 0);
  r[off] = (uint8_t)(tick >> 24);
  r[off + 1] = size;
  r[off + 2] = (uint8_t)(tick >> 16);
  uint8_t *pay = &r[off + 3];
  pay[0] = imu ? 0x80 : 0x00;
  pay[1] = (uint8_t)(tick >> 8);
  for (int i = 0; i < 6; i++) {
    uint16_t v = (uint16_t)(i < 3 ? acc[i] : gyro[i - 3]);
    pay[2 + 2 * i] = (uint8_t)(v & 0xff);
    pay[3 + 2 * i] = (uint8_t)(v >> 8);
  }
}

bool Same(const ImuSample &s, double arrival, uint32_t tick, const int16_t acc[3], const int16_t gyro[3]) {
  if (s.arrival != arrival || s.tick != (tick & 0xffffff00u)) return false;
  for (int i = 0; i < 3; i++)
    if (s.acc[i] != acc[i] || s.gyro[i] != gyro[i]) return false;
  return true;
}

class FakePort : public ReceiverPort {
 public:
  explicit FakePort(std::deque<std::vector<uint8_t>> reports, bool end) : reports_(std::move(reports)), end_(end) {}
  int Read(uint8_t *buf, size_t size, double timeout_s) override {
    if (reports_.empty()) {
      if (end_) return -1;
      std::this_thread::sleep_for(std::chrono::milliseconds((int)(timeout_s * 1000)));
      return 0;
    }
    std::vector<uint8_t> r = reports_.front();
    reports_.pop_front();
    size_t n = r.size() < size ? r.size() : size;
    std::memcpy(buf, r.data(), n);
    return (int)n;
  }

 private:
  std::deque<std::vector<uint8_t>> reports_;
  bool end_;
};

class FakeHid : public ReceiverHid {
 public:
  std::vector<platform::HidDeviceInfo> devices;
  std::deque<std::vector<uint8_t>> reports;
  bool end = true;
  std::vector<std::string> opened;
  int enumerations = 0;

  std::vector<platform::HidDeviceInfo> Enumerate(uint16_t vendor_id) override {
    enumerations++;
    std::vector<platform::HidDeviceInfo> out;
    for (auto &d : devices)
      if (d.vendor_id == vendor_id) out.push_back(d);
    return out;
  }
  std::unique_ptr<ReceiverPort> Open(const std::string &path) override {
    opened.push_back(path);
    return std::make_unique<FakePort>(opened.size() == 1 ? reports : std::deque<std::vector<uint8_t>>(), end);
  }
};

struct Sink : ImuSink {
  std::mutex m;
  std::vector<std::pair<std::string, ImuSample>> got;
  void OnImu(const std::string &source, const ImuSample &s) override {
    std::lock_guard<std::mutex> g(m);
    got.push_back({source, s});
  }
};

platform::HidDeviceInfo Dev(const char *path, uint16_t vid, const char *serial) {
  platform::HidDeviceInfo d;
  d.path = path;
  d.vendor_id = vid;
  d.product_id = 0x2101;
  d.serial = serial;
  return d;
}

bool WaitDone(const ImuSource &s) {
  for (int i = 0; i < 500 && !s.Done(); i++) std::this_thread::sleep_for(std::chrono::milliseconds(10));
  return s.Done();
}

std::string Lower(std::string s) {
  for (char &c : s) c = (char)std::tolower((unsigned char)c);
  return s;
}

}  // namespace

TEST_CASE("receiver report: encoded reports decode to the same samples") {
  std::mt19937 rng(12345);
  std::uniform_int_distribution<int> v16(-32768, 32767);
  for (int k = 0; k < 1000; k++) {
    int16_t a1[3], g1[3], a2[3], g2[3];
    for (int i = 0; i < 3; i++) {
      a1[i] = (int16_t)v16(rng);
      g1[i] = (int16_t)v16(rng);
      a2[i] = (int16_t)v16(rng);
      g2[i] = (int16_t)v16(rng);
    }
    uint32_t t1 = rng(), t2 = rng();
    std::vector<uint8_t> r(64, 0);
    r[0] = 0x24;
    Packet(r, 1, t1, a1, g1, 26);
    Packet(r, 30, t2, a2, g2, 20);
    ImuSample s[2];
    REQUIRE(DecodeReceiverReport(r.data(), r.size(), 1.5, s) == 2);
    CHECK(Same(s[0], 1.5, t1, a1, g1));
    CHECK(Same(s[1], 1.5, t2, a2, g2));

    r[0] = 0x23;
    REQUIRE(DecodeReceiverReport(r.data(), r.size(), 2.5, s) == 1);
    CHECK(Same(s[0], 2.5, t1, a1, g1));
  }
}

TEST_CASE("receiver report: malformed and short reports are dropped") {
  const int16_t a[3] = {100, -200, 4096}, g[3] = {-1, 2, -3};
  std::vector<uint8_t> r(64, 0);
  r[0] = 0x23;
  Packet(r, 1, 0x12345600u, a, g);
  ImuSample s[2];
  REQUIRE(DecodeReceiverReport(r.data(), r.size(), 0, s) == 1);

  SUBCASE("other report id") {
    r[0] = 0x25;
    CHECK(DecodeReceiverReport(r.data(), r.size(), 0, s) == 0);
  }
  SUBCASE("under 2 bytes") {
    CHECK(DecodeReceiverReport(r.data(), 1, 0, s) == 0);
    CHECK(DecodeReceiverReport(r.data(), 0, 0, s) == 0);
    CHECK(DecodeReceiverReport(nullptr, 10, 0, s) == 0);
  }
  SUBCASE("packet size under 15") {
    r[2] = 14;
    CHECK(DecodeReceiverReport(r.data(), r.size(), 0, s) == 0);
  }
  SUBCASE("packet past the report's end") {
    CHECK(DecodeReceiverReport(r.data(), 1 + 3 + 15 - 1, 0, s) == 1);
    CHECK(DecodeReceiverReport(r.data(), 1 + 3 + 15 - 2, 0, s) == 0);
    CHECK(DecodeReceiverReport(r.data(), 3, 0, s) == 0);
  }
  SUBCASE("no IMU flag") {
    r[4] = 0x7f;
    CHECK(DecodeReceiverReport(r.data(), r.size(), 0, s) == 0);
  }
  SUBCASE("heartbeat") {
    r[4] = 0xE2;
    CHECK(DecodeReceiverReport(r.data(), r.size(), 0, s) == 0);
  }
  SUBCASE("0x24 with a short second packet") {
    r[0] = 0x24;
    Packet(r, 30, 0x01020300u, a, g);
    CHECK(DecodeReceiverReport(r.data(), 30 + 3 + 15 - 1, 0, s) == 2);
    CHECK(DecodeReceiverReport(r.data(), 30 + 3 + 15 - 2, 0, s) == 1);
    CHECK(DecodeReceiverReport(r.data(), 32, 0, s) == 1);
  }
}

TEST_CASE("valve_receiver: source key, samples, end and the 10 s retry") {
  auto hid = std::make_shared<FakeHid>();
  hid->devices = {Dev("hid-a", 0x28de, "LHR-00000001"), Dev("hid-b", 0x28de, "LHR-00000001"),
                  Dev("hid-c", 0x6767, "LHR-00000002")};
  const int16_t a[3] = {1, 2, 3}, g[3] = {4, 5, 6};
  for (int k = 0; k < 3; k++) {
    std::vector<uint8_t> r(64, 0);
    r[0] = 0x24;
    Packet(r, 1, 0x100u * (uint32_t)(2 * k + 1), a, g);
    Packet(r, 30, 0x100u * (uint32_t)(2 * k + 2), a, g);
    hid->reports.push_back(r);
  }
  hid->reports.push_back({0x23, 0x00});  // too short: no sample
  std::atomic<double> now{100.0};
  ValveReceiverOptions o;
  o.hid = hid;
  o.clock = [&] { return now.load(); };
  o.all_interfaces = false;
  auto p = MakeValveReceiverProvider(o);

  HostDevice d1{1, "LHR-00000005", "LHR-00000001"}, d2{2, "LHR-00000006", "LHR-00000001"};
  HostDevice d3{3, "LHR-00000007", "LHR-00000002"}, d4{4, "LHR-00000008", ""};
  CHECK(p->SourceFor(d1) == "LHR-00000001");
  CHECK(p->SourceFor(d2) == "LHR-00000001");  // a shared receiver: one key for both devices
  CHECK(p->SourceFor(d3) == "");              // vendor 6767
  CHECK(p->SourceFor(d4) == "");
  CHECK(hid->enumerations == 1);
  ImuCalibration c;
  CHECK_FALSE(p->Calibration("LHR-00000005", "LHR-00000001", &c));
  CHECK(p->Open("LHR-00000002") == nullptr);

  auto src = p->Open("LHR-00000001");
  REQUIRE(src);
  CHECK(hid->opened == std::vector<std::string>{"hid-a"});
  CHECK(src->Key() == "LHR-00000001");
  Sink sink;
  REQUIRE(src->Start(&sink));
  REQUIRE(WaitDone(*src));
  src->Stop();
  CHECK(src->Samples() == 6);
  REQUIRE(sink.got.size() == 6);
  for (size_t i = 0; i < 6; i++) {
    CHECK(sink.got[i].first == "LHR-00000001");
    CHECK(sink.got[i].second.tick == 0x100u * (uint32_t)(i + 1));
    CHECK(sink.got[i].second.arrival == 100.0);
  }
  CHECK(p->Open("LHR-00000001") == nullptr);
  now = 109.9;
  CHECK(p->Open("LHR-00000001") == nullptr);
  now = 110.0;
  CHECK(p->Open("LHR-00000001") != nullptr);
}

TEST_CASE("valve_receiver: every interface of the serial, and Stop") {
  auto hid = std::make_shared<FakeHid>();
  hid->devices = {Dev("hid-a", 0x28de, "LHR-00000001"), Dev("hid-b", 0x28de, "LHR-00000001"),
                  Dev("hid-c", 0x28de, "LHR-00000003")};
  hid->end = false;
  double now = 5;
  ValveReceiverOptions o;
  o.hid = hid;
  o.clock = [&] { return now; };
  o.all_interfaces = true;
  auto p = MakeValveReceiverProvider(o);
  auto src = p->Open("LHR-00000001");
  REQUIRE(src);
  CHECK(hid->opened == std::vector<std::string>{"hid-a", "hid-b"});
  Sink sink;
  REQUIRE(src->Start(&sink));
  CHECK_FALSE(src->Start(&sink));
  std::this_thread::sleep_for(std::chrono::milliseconds(50));
  CHECK_FALSE(src->Done());
  src->Stop();
  CHECK(src->Done());
  CHECK(src->Samples() == 0);
}

TEST_CASE("device_config: calibration from lighthouse/<serial>/config.json") {
  std::random_device rd;
  std::filesystem::path dir =
      std::filesystem::temp_directory_path() / ("lhsync-imu-" + std::to_string(rd()) + std::to_string(rd()));
  std::filesystem::create_directories(dir / "lighthouse" / Lower("LHR-00000001"));
  std::filesystem::create_directories(dir / "lighthouse" / Lower("LHR-00000002"));
  const std::string config =
      R"({"imu":{"plus_x":[0,0,1],"plus_z":[0,1,0],"position":[0.01,0.02,0.03],)"
      R"("acc_bias":[0.1,-0.2,0.3],"acc_scale":[1.01,0.99,1.02]},)"
      R"("head":{"plus_x":[1,0,0],"plus_z":[0,0,1],"position":[0,0,0]}})";
  {
    std::ofstream f(dir / "lighthouse" / Lower("LHR-00000001") / "config.json", std::ios::binary);
    f << config;
  }
  {
    std::ofstream f(dir / "lighthouse" / Lower("LHR-00000002") / "config.json", std::ios::binary);
    f << R"({"imu":{"plus_x":[0,0,1]}})";
  }
  auto p = MakeDeviceConfigProvider(dir.string());
  ImuCalibration c, want;
  REQUIRE(ParseImuCalibration(config, &want));
  REQUIRE(p->Calibration("LHR-00000001", "", &c));
  CHECK(c.bias.x == want.bias.x);
  CHECK(c.bias.y == want.bias.y);
  CHECK(c.scale.z == want.scale.z);
  CHECK(c.r_head.x == want.r_head.x);
  CHECK(c.r_head.z == want.r_head.z);
  for (int i = 0; i < 3; i++)
    for (int j = 0; j < 3; j++) CHECK(c.head_imu.m[i][j] == want.head_imu.m[i][j]);
  CHECK(c.bias.y == doctest::Approx(-0.2));
  CHECK_FALSE(p->Calibration("LHR-00000002", "", &c));  // not a full config
  CHECK_FALSE(p->Calibration("LHR-00000009", "", &c));  // no file
  CHECK_FALSE(p->Calibration("../lighthouse/" + Lower("LHR-00000001"), "", &c));
  CHECK_FALSE(p->Calibration("", "", &c));
  HostDevice d{1, "LHR-00000001", "LHR-00000005"};
  CHECK(p->SourceFor(d) == "");
  CHECK(p->Open("LHR-00000005") == nullptr);

  // openhouse's: <serial>.json in one folder.
  auto flat = MakeDeviceFileProvider((dir / "preinit").string());
  CHECK_FALSE(flat->Calibration("LHR-00000001", "", &c));
  std::filesystem::create_directories(dir / "preinit");
  {
    std::ofstream f(dir / "preinit" / "LHR-00000001.json", std::ios::binary);
    f << config;
  }
  c = ImuCalibration();
  REQUIRE(flat->Calibration("LHR-00000001", "", &c));
  CHECK(c.bias.y == want.bias.y);
  CHECK_FALSE(flat->Calibration("../preinit/LHR-00000001", "", &c));
  std::error_code ec;
  std::filesystem::remove_all(dir, ec);
}

#ifndef _WIN32
TEST_CASE("hidraw: uevent text") {
  uint16_t vid = 0, pid = 0;
  std::string serial;
  REQUIRE(platform::ParseHidUevent("DRIVER=hid-generic\nHID_ID=0003:000028DE:00002101\nHID_NAME=Receiver\n"
                                   "HID_UNIQ=LHR-00000001\nMODALIAS=hid:b0003g0001v000028DEp00002101\n",
                                   &vid, &pid, &serial));
  CHECK(vid == 0x28de);
  CHECK(pid == 0x2101);
  CHECK(serial == "LHR-00000001");
  REQUIRE(platform::ParseHidUevent("HID_UNIQ=\r\nHID_ID=0003:00006767:00000727\r\n", &vid, &pid, &serial));
  CHECK(vid == 0x6767);
  CHECK(pid == 0x0727);
  CHECK(serial == "");
  REQUIRE(platform::ParseHidUevent("HID_ID=0005:000028de:00002300", &vid, &pid, &serial));
  CHECK(vid == 0x28de);
  CHECK_FALSE(platform::ParseHidUevent("HID_NAME=x\nHID_UNIQ=LHR-00000001\n", &vid, &pid, &serial));
  CHECK_FALSE(platform::ParseHidUevent("HID_ID=0003:000028DE\n", &vid, &pid, &serial));
  CHECK_FALSE(platform::ParseHidUevent("HID_ID=0003:0001028DE:00002101\n", &vid, &pid, &serial));
  CHECK_FALSE(platform::ParseHidUevent("HID_ID=0003:0000XXDE:00002101\n", &vid, &pid, &serial));
  CHECK_FALSE(platform::ParseHidUevent("", &vid, &pid, &serial));
}

TEST_CASE("hidraw: enumeration runs") {
  auto list = platform::HidEnumerate(0x28de);
  for (auto &d : list) CHECK(d.vendor_id == 0x28de);
  CHECK(platform::HidSupported());
}
#endif
