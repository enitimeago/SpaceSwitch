#include <atomic>
#include <chrono>
#include <cstring>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <random>
#include <set>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "core/gravity/imu.h"
#include "service/imu/doorman_receiver.h"
#include "service/imu/doorman_report.h"
#include "service/imu/imu_provider.h"
#include "third_party/doctest/doctest.h"

using namespace lhsync;

namespace {

using Bytes = std::vector<uint8_t>;

const char *const kSerialA = "0123456789ABCDEF";
const char *const kSerialB = "00000000DEADBEEF";

// [len][frame]
Bytes Item(const Bytes &frame) {
  Bytes b{(uint8_t)frame.size()};
  b.insert(b.end(), frame.begin(), frame.end());
  return b;
}

Bytes Cat(std::initializer_list<Bytes> parts) {
  Bytes b;
  for (const auto &p : parts) b.insert(b.end(), p.begin(), p.end());
  return b;
}

// Frame 'p': accelerometer a, gyroscope g, 48 MHz time tick, sequence byte seq.
Bytes ImuFrame(uint32_t tick, const int16_t a[3], const int16_t g[3], uint8_t seq = 0) {
  Bytes f(18, 0);
  f[0] = 'p';
  for (int i = 0; i < 6; i++) {
    uint16_t v = (uint16_t)(i < 3 ? a[i] : g[i - 3]);
    f[1 + 2 * i] = (uint8_t)(v & 0xff);
    f[2 + 2 * i] = (uint8_t)(v >> 8);
  }
  for (int i = 0; i < 4; i++) f[13 + i] = (uint8_t)(tick >> (8 * i));
  f[17] = seq;
  return f;
}

Bytes ImuFrame(uint32_t tick) {
  const int16_t a[3] = {1, 2, 3}, g[3] = {4, 5, 6};
  return ImuFrame(tick, a, g);
}

// A 64-byte report: header, then body, then zeros. n: the n byte (default: body size).
Bytes Report(Bytes header, const Bytes &body, int n = -1) {
  header.push_back((uint8_t)(n < 0 ? body.size() : (size_t)n));
  Bytes r = header;
  r.insert(r.end(), body.begin(), body.end());
  if (r.size() < 64) r.resize(64, 0);
  return r;
}
Bytes R80(int slot, const Bytes &body, int n = -1) { return Report({0x80, (uint8_t)slot}, body, n); }
Bytes R81(int slot, const Bytes &body, int n = -1) { return Report({0x81, (uint8_t)slot}, body, n); }
Bytes R82(int slot, int seq, int first, const Bytes &body) {
  Bytes r{0x82, (uint8_t)slot, (uint8_t)body.size(), (uint8_t)seq, (uint8_t)first};
  r.insert(r.end(), body.begin(), body.end());
  if (r.size() < 64) r.resize(64, 0);
  return r;
}

struct Frames {
  std::vector<std::pair<int, Bytes>> got;
  DoormanParser::FrameFn fn() {
    return [this](int slot, const uint8_t *f, size_t n) { got.push_back({slot, Bytes(f, f + n)}); };
  }
};

void Feed(DoormanParser &p, Frames &out, const Bytes &r) { p.Feed(r.data(), r.size(), out.fn()); }

// ----------------------------------------------------------------------------------------------- fake HID

struct Script {
  std::mutex m;
  std::deque<Bytes> reports;
  bool fail = false;
  int reads = 0;
  void Push(const Bytes &r) {
    std::lock_guard<std::mutex> g(m);
    reports.push_back(r);
  }
  void Fail() {
    std::lock_guard<std::mutex> g(m);
    fail = true;
  }
  bool Empty() {
    std::lock_guard<std::mutex> g(m);
    return reports.empty();
  }
};

class FakePort : public ReceiverPort {
 public:
  FakePort(std::shared_ptr<Script> s, bool id_byte) : s_(std::move(s)), id_byte_(id_byte) {}
  int Read(uint8_t *buf, size_t size, double timeout_s) override {
    {
      std::lock_guard<std::mutex> g(s_->m);
      s_->reads++;
      if (s_->fail) return -1;
      if (!s_->reports.empty()) {
        Bytes r = s_->reports.front();
        s_->reports.pop_front();
        if (id_byte_) r.insert(r.begin(), 0x00);
        size_t n = r.size() < size ? r.size() : size;
        std::memcpy(buf, r.data(), n);
        return (int)n;
      }
    }
    if (timeout_s > 0) std::this_thread::sleep_for(std::chrono::microseconds((int)(timeout_s * 1e6)));
    return 0;
  }

 private:
  std::shared_ptr<Script> s_;
  bool id_byte_;
};

class FakeHid : public ReceiverHid {
 public:
  explicit FakeHid(bool id_byte) : id_byte_(id_byte) {}
  std::mutex m;
  std::vector<platform::HidDeviceInfo> devices;
  std::map<std::string, std::shared_ptr<Script>> scripts;  // by path
  std::set<std::string> closed_paths;                      // Open of these fails
  std::vector<std::string> opened;
  int enumerations = 0;

  // A dongle with 5 interfaces "<serial>-0" .. "<serial>-4".
  void AddDongle(const std::string &serial, uint16_t product = kDoormanProductId) {
    std::lock_guard<std::mutex> g(m);
    for (int i = 0; i < 5; i++) {
      platform::HidDeviceInfo d;
      d.path = serial + "-" + std::to_string(i);
      d.vendor_id = kDoormanVendorId;
      d.product_id = product;
      d.serial = serial;
      devices.push_back(d);
      scripts[d.path] = std::make_shared<Script>();
    }
  }
  std::shared_ptr<Script> Port(const std::string &serial, int iface) {
    std::lock_guard<std::mutex> g(m);
    return scripts[serial + "-" + std::to_string(iface)];
  }
  size_t Opened() {
    std::lock_guard<std::mutex> g(m);
    return opened.size();
  }

  std::vector<platform::HidDeviceInfo> Enumerate(uint16_t vendor_id) override {
    std::lock_guard<std::mutex> g(m);
    enumerations++;
    std::vector<platform::HidDeviceInfo> out;
    for (const auto &d : devices)
      if (d.vendor_id == vendor_id) out.push_back(d);
    return out;
  }
  std::unique_ptr<ReceiverPort> Open(const std::string &path) override {
    std::lock_guard<std::mutex> g(m);
    if (closed_paths.count(path) || !scripts.count(path)) return nullptr;
    opened.push_back(path);
    return std::make_unique<FakePort>(scripts[path], id_byte_);
  }

 private:
  bool id_byte_;
};

struct Sink : ImuSink {
  std::mutex m;
  std::vector<std::pair<std::string, ImuSample>> got;
  void OnImu(const std::string &source, const ImuSample &s) override {
    std::lock_guard<std::mutex> g(m);
    got.push_back({source, s});
  }
  size_t Count() {
    std::lock_guard<std::mutex> g(m);
    return got.size();
  }
  std::vector<uint32_t> Ticks() {
    std::lock_guard<std::mutex> g(m);
    std::vector<uint32_t> t;
    for (const auto &e : got) t.push_back(e.second.tick);
    return t;
  }
  std::set<std::string> Keys() {
    std::lock_guard<std::mutex> g(m);
    std::set<std::string> k;
    for (const auto &e : got) k.insert(e.first);
    return k;
  }
};

bool WaitFor(const std::function<bool()> &pred) {
  for (int i = 0; i < 1000; i++) {
    if (pred()) return true;
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }
  return pred();
}

std::string Key(const std::string &serial, int slot) { return "OHDG-" + serial + "/" + std::to_string(slot); }

struct Rig {
  std::shared_ptr<FakeHid> hid;
  std::atomic<double> now{100.0};
  std::unique_ptr<ImuProvider> p;
  explicit Rig(bool id_byte = false) : hid(std::make_shared<FakeHid>(id_byte)) {
    DoormanOptions o;
    o.hid = hid;
    o.clock = [this] { return now.load(); };
    o.report_id_byte = id_byte;
    p = MakeDoormanProvider(o);
  }
};

}  // namespace

// ----------------------------------------------------------------------------------------------- 0x80

TEST_CASE("doorman report 0x80: one, several and zero items") {
  DoormanParser p;
  Frames f;
  const Bytes a{'B', 0x55}, b = ImuFrame(7), c{'q', 1, 2, 3, 4, 5, 6, 7, 8};
  Feed(p, f, R80(2, Item(a)));
  REQUIRE(f.got.size() == 1);
  CHECK(f.got[0] == std::make_pair(2, a));
  f.got.clear();
  Feed(p, f, R80(9, Cat({Item(a), Item(b), Item(c)})));
  REQUIRE(f.got.size() == 3);
  CHECK(f.got[0] == std::make_pair(9, a));
  CHECK(f.got[1] == std::make_pair(9, b));
  CHECK(f.got[2] == std::make_pair(9, c));
  f.got.clear();
  Feed(p, f, R80(0, {}));
  CHECK(f.got.empty());
}

TEST_CASE("doorman report 0x80: an item cut by the report's end, a zero length item, a slot of 10") {
  DoormanParser p;
  Frames f;
  const Bytes a{'B', 0x55}, b = ImuFrame(7);
  SUBCASE("item past n") {
    Bytes body = Cat({Item(a), Item(b)});
    Feed(p, f, R80(1, body, (int)body.size() - 1));
    REQUIRE(f.got.size() == 1);
    CHECK(f.got[0].second == a);
  }
  SUBCASE("item past the report's end") {
    Bytes body = Cat({Item(a), Item(b)});
    Bytes r = R80(1, body);
    r.resize(3 + body.size() - 1);
    Feed(p, f, r);
    REQUIRE(f.got.size() == 1);
    CHECK(f.got[0].second == a);
  }
  SUBCASE("zero length item ends the items") {
    Feed(p, f, R80(1, Cat({Item(a), Bytes{0}, Item(b)})));
    REQUIRE(f.got.size() == 1);
    CHECK(f.got[0].second == a);
  }
  SUBCASE("slot 10 and above") {
    Feed(p, f, R80(10, Item(a)));
    Feed(p, f, R80(255, Item(a)));
    CHECK(f.got.empty());
    Feed(p, f, R80(9, Item(a)));
    CHECK(f.got.size() == 1);
  }
  SUBCASE("short and other reports") {
    Bytes r = R80(1, Item(a));
    p.Feed(r.data(), 2, f.fn());
    p.Feed(nullptr, 64, f.fn());
    Feed(p, f, Report({0x01, 0x05}, {0x00, 0x80, 0x01, 0x02, 'p'}));  // a command reply
    Feed(p, f, Report({0x00, 0x80}, Item(a)));                         // a report id byte before the report
    CHECK(f.got.empty());
  }
}

// ----------------------------------------------------------------------------------------------- 0x81

TEST_CASE("doorman report 0x81: fragments") {
  DoormanParser p;
  Frames f;
  Bytes big(70);
  big[0] = 'P';
  for (size_t i = 1; i < big.size(); i++) big[i] = (uint8_t)i;
  const Bytes whole = Item(big);  // 71 bytes
  SUBCASE("across 2 reports") {
    Feed(p, f, R81(4, Bytes(whole.begin(), whole.begin() + 61)));
    CHECK(f.got.empty());
    Feed(p, f, R81(4, Bytes(whole.begin() + 61, whole.end())));
    REQUIRE(f.got.size() == 1);
    CHECK(f.got[0] == std::make_pair(4, big));
  }
  SUBCASE("across 3 reports, with bytes past the frame dropped") {
    Bytes w = Item(Bytes(big.begin(), big.begin() + 60));  // 61 bytes
    Feed(p, f, R81(4, Bytes(w.begin(), w.begin() + 20)));
    Feed(p, f, R81(4, Bytes(w.begin() + 20, w.begin() + 40)));
    CHECK(f.got.empty());
    Bytes last(w.begin() + 40, w.end());
    last.push_back(0x77);
    Feed(p, f, R81(4, last));
    REQUIRE(f.got.size() == 1);
    CHECK(f.got[0].second == Bytes(big.begin(), big.begin() + 60));
    Feed(p, f, R81(4, Item(Bytes{'B', 1})));
    REQUIRE(f.got.size() == 2);
    CHECK(f.got[1].second == (Bytes{'B', 1}));
  }
  SUBCASE("a 0x80 report between fragments drops the unfinished frame") {
    Feed(p, f, R81(4, Bytes(whole.begin(), whole.begin() + 61)));
    Feed(p, f, R80(4, Item(Bytes{'B', 9})));
    REQUIRE(f.got.size() == 1);
    CHECK(f.got[0].second == (Bytes{'B', 9}));
    Feed(p, f, R81(4, Bytes(whole.begin() + 61, whole.end())));  // its first byte is taken for a length of 60
    CHECK(f.got.size() == 1);
  }
  SUBCASE("a 0x80 report of another slot keeps the unfinished frame") {
    Feed(p, f, R81(4, Bytes(whole.begin(), whole.begin() + 61)));
    Feed(p, f, R80(5, Item(Bytes{'B', 9})));
    Feed(p, f, R81(4, Bytes(whole.begin() + 61, whole.end())));
    REQUIRE(f.got.size() == 2);
    CHECK(f.got[1] == std::make_pair(4, big));
  }
  SUBCASE("a fragment whose start was lost") {
    Bytes tail(whole.begin() + 61, whole.end());  // tail[0] = 60: taken as a length of 60
    Feed(p, f, R81(4, tail));
    CHECK(f.got.empty());
    Feed(p, f, R80(4, {}));  // drops it
    Feed(p, f, R81(4, Item(Bytes{'B', 3})));
    REQUIRE(f.got.size() == 1);
    CHECK(f.got[0].second == (Bytes{'B', 3}));
  }
  SUBCASE("an empty fragment and a zero length") {
    Feed(p, f, R81(4, {}));
    Feed(p, f, R81(4, Bytes{0, 'p'}));
    CHECK(f.got.empty());
    Feed(p, f, R81(4, Item(Bytes{'B', 3})));
    CHECK(f.got.size() == 1);
  }
}

// ----------------------------------------------------------------------------------------------- 0x82

TEST_CASE("doorman report 0x82: packed items") {
  DoormanParser p;
  Frames f;
  const Bytes a = ImuFrame(1), b = ImuFrame(2), c = ImuFrame(3), d{'B', 0x40};
  const Bytes stream = Cat({Item(a), Item(b), Item(c), Item(d)});  // 19 + 19 + 19 + 3 = 60 bytes
  SUBCASE("items across reports") {
    Feed(p, f, R82(3, 10, 0, Bytes(stream.begin(), stream.begin() + 25)));
    REQUIRE(f.got.size() == 1);
    Feed(p, f, R82(3, 11, 0xFF, Bytes(stream.begin() + 25, stream.begin() + 30)));
    CHECK(f.got.size() == 1);
    Feed(p, f, R82(3, 12, 8, Bytes(stream.begin() + 30, stream.end())));
    REQUIRE(f.got.size() == 4);
    CHECK(f.got[0] == std::make_pair(3, a));
    CHECK(f.got[1] == std::make_pair(3, b));
    CHECK(f.got[2] == std::make_pair(3, c));
    CHECK(f.got[3] == std::make_pair(3, d));
  }
  SUBCASE("seq wraps from 255 to 0") {
    Feed(p, f, R82(3, 255, 0, Bytes(stream.begin(), stream.begin() + 25)));
    Feed(p, f, R82(3, 0, 13, Bytes(stream.begin() + 25, stream.end())));
    CHECK(f.got.size() == 4);
  }
  SUBCASE("a seq gap with first at an item start") {
    Feed(p, f, R82(3, 10, 0, Bytes(stream.begin(), stream.begin() + 25)));
    REQUIRE(f.got.size() == 1);
    // seq 11 lost; seq 12 holds bytes 45.. : c's last 12 bytes, then d at offset 12
    Feed(p, f, R82(3, 12, 12, Bytes(stream.begin() + 45, stream.end())));
    REQUIRE(f.got.size() == 2);
    CHECK(f.got[1].second == d);
  }
  SUBCASE("a seq gap with first 0xFF") {
    Feed(p, f, R82(3, 10, 0, Bytes(stream.begin(), stream.begin() + 25)));
    Feed(p, f, R82(3, 12, 0xFF, Bytes(stream.begin() + 25, stream.begin() + 30)));
    CHECK(f.got.size() == 1);
    // the next report, in sequence after the dropped one, is read from its first
    Feed(p, f, R82(3, 13, 8, Bytes(stream.begin() + 30, stream.end())));
    REQUIRE(f.got.size() == 3);
    CHECK(f.got[1].second == c);
    CHECK(f.got[2].second == d);
  }
  SUBCASE("a seq gap with first past n") {
    Feed(p, f, R82(3, 10, 0, Bytes(stream.begin(), stream.begin() + 25)));
    Feed(p, f, R82(3, 12, 6, Bytes(stream.begin() + 25, stream.begin() + 30)));
    CHECK(f.got.size() == 1);
    Feed(p, f, R82(3, 13, 8, Bytes(stream.begin() + 30, stream.end())));
    CHECK(f.got.size() == 3);
  }
  SUBCASE("first equal to n: no item read in that report") {
    Feed(p, f, R82(3, 12, 5, Bytes(stream.begin() + 25, stream.begin() + 30)));
    CHECK(f.got.empty());
    Feed(p, f, R82(3, 13, 0, Bytes(stream.begin() + 38, stream.end())));
    REQUIRE(f.got.size() == 2);
    CHECK(f.got[0].second == c);
  }
  SUBCASE("a zero length inside") {
    Bytes body = Cat({Item(a), Bytes{0}, Item(b)});
    Feed(p, f, R82(3, 1, 0, body));
    REQUIRE(f.got.size() == 1);
    Feed(p, f, R82(3, 2, 0xFF, Item(c)));  // in sequence, but the slot restarts from first
    CHECK(f.got.size() == 1);
    Feed(p, f, R82(3, 3, 0, Item(c)));
    REQUIRE(f.got.size() == 2);
    CHECK(f.got[1].second == c);
  }
  SUBCASE("n cut to the report's end; a slot of 10; under 5 bytes") {
    Bytes r = R82(3, 1, 0, Cat({Item(a), Item(d)}));
    r.resize(5 + 19 + 2);
    Feed(p, f, r);
    CHECK(f.got.size() == 1);
    Feed(p, f, R82(10, 1, 0, Item(a)));
    Bytes s = R82(4, 1, 0, Item(a));
    p.Feed(s.data(), 4, f.fn());
    CHECK(f.got.size() == 1);
  }
  SUBCASE("slots keep their own state") {
    Feed(p, f, R82(3, 10, 0, Bytes(stream.begin(), stream.begin() + 25)));
    Feed(p, f, R82(4, 77, 0, Item(d)));
    Feed(p, f, R82(3, 11, 13, Bytes(stream.begin() + 25, stream.end())));
    REQUIRE(f.got.size() == 5);
    CHECK(f.got[1] == std::make_pair(4, d));
    CHECK(f.got[2] == std::make_pair(3, b));
  }
}

// ----------------------------------------------------------------------------------------------- IMU frames

TEST_CASE("doorman IMU frame") {
  const Bytes f{'p', 0x34, 0x12, 0xFE, 0xFF, 0x00, 0x80, 0xFF, 0x7F, 0x01, 0x00, 0x02, 0x80,
                0x78, 0x56, 0x34, 0xF2, 0x09};
  ImuSample s;
  REQUIRE(DecodeDoormanImu(f.data(), f.size(), 12.25, &s));
  CHECK(s.arrival == 12.25);
  CHECK(s.acc[0] == 0x1234);
  CHECK(s.acc[1] == -2);
  CHECK(s.acc[2] == -32768);
  CHECK(s.gyro[0] == 32767);
  CHECK(s.gyro[1] == 1);
  CHECK(s.gyro[2] == -32766);
  CHECK(s.tick == 0xF2345678u);

  Bytes longer = f;
  longer.push_back(0);
  CHECK_FALSE(DecodeDoormanImu(f.data(), 17, 0, &s));
  CHECK_FALSE(DecodeDoormanImu(longer.data(), longer.size(), 0, &s));
  Bytes q = f;
  q[0] = 'q';
  CHECK_FALSE(DecodeDoormanImu(q.data(), q.size(), 0, &s));
  q[0] = 'P';
  CHECK_FALSE(DecodeDoormanImu(q.data(), q.size(), 0, &s));
  CHECK_FALSE(DecodeDoormanImu(nullptr, 18, 0, &s));

  const int16_t a[3] = {-100, 200, -300}, g[3] = {7, -8, 9};
  Bytes e = ImuFrame(0x01020304u, a, g, 5);
  REQUIRE(DecodeDoormanImu(e.data(), e.size(), 0, &s));
  for (int i = 0; i < 3; i++) {
    CHECK(s.acc[i] == a[i]);
    CHECK(s.gyro[i] == g[i]);
  }
  CHECK(s.tick == 0x01020304u);
}

TEST_CASE("doorman report: order per slot, two slots interleaved and one slot over several interfaces") {
  DoormanParser p;
  Frames f;
  // Reports of slots 0 and 5 interleaved, as on interface 0; then slot 1's reports as read from interfaces 1 and 2.
  Feed(p, f, R80(0, Item(ImuFrame(1))));
  Feed(p, f, R80(5, Item(ImuFrame(101))));
  const Bytes third = ImuFrame(3);
  Feed(p, f, R82(0, 0, 0, Cat({Item(ImuFrame(2)), Bytes{18, third[0], third[1], third[2]}})));
  Feed(p, f, R80(5, Cat({Item(ImuFrame(102)), Item(ImuFrame(103))})));
  Feed(p, f, R82(0, 1, 0xFF, Bytes(third.begin() + 3, third.end())));
  Bytes w = Item(Bytes(40, 'P'));
  Feed(p, f, R81(1, Bytes(w.begin(), w.begin() + 20)));    // interface 1
  Feed(p, f, R81(1, Bytes(w.begin() + 20, w.end())));      // interface 2
  Feed(p, f, R80(1, Item(ImuFrame(201))));                 // interface 1
  std::map<int, std::vector<uint32_t>> ticks;
  for (const auto &e : f.got) {
    ImuSample s;
    if (DecodeDoormanImu(e.second.data(), e.second.size(), 0, &s)) ticks[e.first].push_back(s.tick);
  }
  CHECK(ticks[0] == std::vector<uint32_t>{1, 2, 3});
  CHECK(ticks[5] == std::vector<uint32_t>{101, 102, 103});
  CHECK(ticks[1] == std::vector<uint32_t>{201});
  REQUIRE(f.got.size() == 8);
  CHECK(f.got[6] == std::make_pair(1, Bytes(40, 'P')));
}

TEST_CASE("doorman report: 100000 random reports") {
  std::mt19937 rng(20261209);
  std::uniform_int_distribution<int> byte(0, 255), len(0, 65), pick(0, 9);
  DoormanParser p;
  uint64_t frames = 0, bytes = 0, samples = 0;
  auto fn = [&](int slot, const uint8_t *f, size_t n) {
    CHECK_UNARY(slot >= 0);
    CHECK_UNARY(slot < kDoormanSlots);
    CHECK_UNARY(n >= 1);
    frames++;
    for (size_t i = 0; i < n; i++) bytes += f[i];
    ImuSample s;
    if (DecodeDoormanImu(f, n, 0, &s)) samples++;
  };
  int seq[12] = {0};
  for (int k = 0; k < 100000; k++) {
    Bytes built;
    if (k % 2) {
      // a well-formed report of random items, then cut or with one byte changed
      int type = 0x80 + byte(rng) % 3, slot = byte(rng) % 12;
      built = {(uint8_t)type, (uint8_t)slot, 0};
      if (type == 0x82) {
        built.push_back((uint8_t)(byte(rng) % 8 ? seq[slot]++ : byte(rng)));
        built.push_back((uint8_t)(byte(rng) % 4 ? 0 : byte(rng) % 70));
      }
      while (built.size() < 64) {
        int fl = byte(rng) % 4 ? 18 : byte(rng) % 30;
        Bytes f((size_t)fl, 0);
        for (auto &b : f) b = (uint8_t)byte(rng);
        if (fl > 0) f[0] = byte(rng) % 4 ? 'p' : (uint8_t)byte(rng);
        Bytes it = Item(f);
        built.insert(built.end(), it.begin(), it.end());
      }
      built.resize(64);
      built[2] = (uint8_t)(64 - (type == 0x82 ? 5 : 3));
      if (pick(rng) < 3) built.resize((size_t)len(rng) % 65);
      if (!built.empty() && pick(rng) < 2) built[(size_t)byte(rng) % built.size()] = (uint8_t)byte(rng);
    }
    size_t n = k % 2 ? built.size() : (size_t)len(rng);
    std::unique_ptr<uint8_t[]> r(new uint8_t[n ? n : 1]);
    for (size_t i = 0; i < n; i++) r[i] = k % 2 ? built[i] : (uint8_t)byte(rng);
    int c = pick(rng);
    if (k % 2 == 0) {
      if (n > 0 && c < 9) r[0] = (uint8_t)(0x80 + c % 3);
      if (n > 1 && c < 7) r[1] = (uint8_t)(byte(rng) % 12);
      if (n > 3 && c < 4) r[3] = (uint8_t)(k & 0xFF);
      if (n > 4 && c < 2) r[4] = (uint8_t)(byte(rng) % 8);
    }
    p.Feed(r.get(), n, fn);
  }
  CHECK(frames > 10000);
  CHECK(samples > 10000);
  MESSAGE("frames " << frames << " samples " << samples << " byte sum " << bytes);
}

// ----------------------------------------------------------------------------------------------- provider

TEST_CASE("doorman provider: receiver names") {
  std::string serial;
  int slot = -1;
  CHECK(ParseDoormanReceiver("OHDG-0123456789ABCDEF/0", &serial, &slot));
  CHECK(serial == kSerialA);
  CHECK(slot == 0);
  CHECK(ParseDoormanReceiver("OHDG-0123456789abcdef/9", &serial, &slot));
  CHECK(serial == "0123456789abcdef");
  CHECK(slot == 9);
  for (const char *bad : {"", "OHDG-", "OHDG-/3", "OHDG-0123456789ABCDEF", "OHDG-0123456789ABCDEF/", "OHDG-0123/10",
                          "OHDG-0123/a", "OHDG-01/23/4", "ohdg-0123/4", "LHR-00000001", "OHDG-0123/-1"})
    CHECK_FALSE(ParseDoormanReceiver(bad, &serial, &slot));
}

TEST_CASE("doorman provider: SourceFor") {
  Rig r;
  r.hid->AddDongle(kSerialA);
  r.hid->AddDongle("1111111111111111", 0x0728);  // vendor 6767, another product
  r.hid->AddDongle("abcdef0123456789");          // a lower-case serial as the dongle gives it
  auto &p = *r.p;
  CHECK(p.SourceFor({1, "LHR-00000001", Key(kSerialA, 3)}) == Key(kSerialA, 3));
  CHECK(p.SourceFor({1, "LHR-00000001", "OHDG-0123456789abcdef/3"}) == "OHDG-0123456789abcdef/3");
  CHECK(p.SourceFor({2, "LHR-00000002", Key(kSerialB, 3)}) == "");
  CHECK(p.SourceFor({2, "LHR-00000002", Key("1111111111111111", 3)}) == "");
  CHECK(p.SourceFor({3, "LHR-00000003", "OHDG-" + std::string(kSerialA)}) == "");
  CHECK(p.SourceFor({3, "LHR-00000003", "OHDG-" + std::string(kSerialA) + "/10"}) == "");
  CHECK(p.SourceFor({3, "LHR-00000003", kSerialA}) == "");
  CHECK(p.SourceFor({3, "LHR-00000003", ""}) == "");
  CHECK(p.SourceFor({4, "LHR-00000004", "OHDG-abcdef0123456789/7"}) == "OHDG-abcdef0123456789/7");
  CHECK(p.SourceFor({4, "LHR-00000004", "OHDG-ABCDEF0123456789/7"}) == "OHDG-ABCDEF0123456789/7");
  CHECK(r.hid->enumerations == 1);
  r.hid->AddDongle(kSerialB);
  CHECK(p.SourceFor({2, "LHR-00000002", Key(kSerialB, 3)}) == "");  // the list is under 5 s old
  r.now = 105.0;
  CHECK(p.SourceFor({2, "LHR-00000002", Key(kSerialB, 3)}) == Key(kSerialB, 3));
  CHECK(r.hid->enumerations == 2);
  ImuCalibration c;
  CHECK_FALSE(p.Calibration("LHR-00000001", Key(kSerialA, 3), &c));
  CHECK(p.Open(Key("2222222222222222", 1)) == nullptr);
  CHECK(p.Open("OHDG-0123456789ABCDEF/10") == nullptr);
  CHECK(r.hid->Opened() == 0);
}

TEST_CASE("doorman provider: two sources of one dongle, start while running, one stops") {
  Rig r(true);
  r.hid->AddDongle(kSerialA);
  auto a = r.p->Open(Key(kSerialA, 0));
  auto b = r.p->Open(Key(kSerialA, 1));
  REQUIRE(a);
  REQUIRE(b);
  CHECK(a->Key() == Key(kSerialA, 0));
  CHECK(r.hid->Opened() == 0);
  Sink sa, sb;
  REQUIRE(a->Start(&sa));
  CHECK_FALSE(a->Start(&sa));
  CHECK(r.hid->Opened() == 5);
  auto i0 = r.hid->Port(kSerialA, 0), i1 = r.hid->Port(kSerialA, 1);
  i0->Push(R80(0, Cat({Item(ImuFrame(1)), Item(ImuFrame(2))})));
  i1->Push(R80(1, Item(ImuFrame(1001))));
  REQUIRE(WaitFor([&] { return sa.Count() == 2 && i1->Empty(); }));
  CHECK(sa.Ticks() == std::vector<uint32_t>{1, 2});
  CHECK(sa.got[0].second.arrival == 100.0);
  CHECK(sa.got[0].second.acc[2] == 3);

  r.now = 101.0;
  REQUIRE(b->Start(&sb));
  CHECK(r.hid->Opened() == 5);  // one reader per dongle
  i1->Push(R80(1, Item(ImuFrame(1002))));
  i0->Push(R80(0, Item(ImuFrame(3))));
  i1->Push(R82(1, 0, 0, Cat({Item(ImuFrame(1003)), Item(Bytes{'B', 1})})));
  REQUIRE(WaitFor([&] { return sa.Count() == 3 && sb.Count() == 2; }));
  CHECK(sb.Ticks() == std::vector<uint32_t>{1002, 1003});
  CHECK(sb.got[0].second.arrival == 101.0);
  CHECK(sa.Keys() == std::set<std::string>{Key(kSerialA, 0)});
  CHECK(sb.Keys() == std::set<std::string>{Key(kSerialA, 1)});

  auto t0 = std::chrono::steady_clock::now();
  a->Stop();
  CHECK(std::chrono::steady_clock::now() - t0 < std::chrono::milliseconds(500));
  CHECK(a->Done());
  CHECK_FALSE(b->Done());
  i0->Push(R80(0, Item(ImuFrame(4))));
  i1->Push(R82(1, 1, 0, Item(ImuFrame(1004))));
  REQUIRE(WaitFor([&] { return sb.Count() == 3 && i0->Empty(); }));
  CHECK(sa.Count() == 3);
  CHECK(a->Samples() == 3);
  CHECK(b->Samples() == 3);
  b->Stop();
  CHECK(b->Done());
  CHECK(b->Samples() == 3);
}

TEST_CASE("doorman provider: one slot's reports over several interfaces stay in order") {
  Rig r;
  r.hid->AddDongle(kSerialA);
  auto a = r.p->Open(Key(kSerialA, 6));
  Sink sa;
  REQUIRE(a->Start(&sa));
  for (uint32_t k = 0; k < 10; k++) {
    auto port = r.hid->Port(kSerialA, (int)(k % 5));
    port->Push(R80(6, Item(ImuFrame(k))));
    REQUIRE(WaitFor([&] { return sa.Count() == k + 1; }));
  }
  std::vector<uint32_t> want{0, 1, 2, 3, 4, 5, 6, 7, 8, 9};
  CHECK(sa.Ticks() == want);
  a->Stop();
}

TEST_CASE("doorman provider: a read error ends every source of the dongle; Open waits 10 s; two dongles") {
  Rig r;
  r.hid->AddDongle(kSerialA);
  r.hid->AddDongle(kSerialB);
  auto a0 = r.p->Open(Key(kSerialA, 0));
  auto a7 = r.p->Open(Key(kSerialA, 7));
  auto b0 = r.p->Open(Key(kSerialB, 0));
  REQUIRE(a0);
  REQUIRE(a7);
  REQUIRE(b0);
  Sink s0, s7, sb;
  REQUIRE(a0->Start(&s0));
  REQUIRE(a7->Start(&s7));
  REQUIRE(b0->Start(&sb));
  CHECK(r.hid->Opened() == 10);
  r.hid->Port(kSerialA, 0)->Push(R80(0, Item(ImuFrame(1))));
  r.hid->Port(kSerialB, 0)->Push(R80(0, Item(ImuFrame(2))));
  r.hid->Port(kSerialA, 2)->Push(R80(7, Item(ImuFrame(3))));
  REQUIRE(WaitFor([&] { return s0.Count() == 1 && sb.Count() == 1 && s7.Count() == 1; }));
  CHECK(s0.Ticks() == std::vector<uint32_t>{1});
  CHECK(sb.Ticks() == std::vector<uint32_t>{2});
  CHECK(s7.Ticks() == std::vector<uint32_t>{3});
  CHECK(sb.Keys() == std::set<std::string>{Key(kSerialB, 0)});

  r.hid->Port(kSerialA, 3)->Fail();
  REQUIRE(WaitFor([&] { return a0->Done() && a7->Done(); }));
  CHECK_FALSE(b0->Done());
  CHECK(r.p->Open(Key(kSerialA, 0)) == nullptr);
  CHECK(r.p->Open(Key(kSerialA, 5)) == nullptr);
  CHECK(r.p->Open(Key(kSerialB, 5)) != nullptr);
  r.hid->Port(kSerialB, 0)->Push(R80(0, Item(ImuFrame(4))));
  REQUIRE(WaitFor([&] { return sb.Count() == 2; }));
  a0->Stop();
  a7->Stop();
  r.now = 109.9;
  CHECK(r.p->Open(Key(kSerialA, 0)) == nullptr);
  r.now = 110.0;
  {
    std::lock_guard<std::mutex> g(r.hid->m);
    r.hid->scripts[std::string(kSerialA) + "-3"]->fail = false;
  }
  auto again = r.p->Open(Key(kSerialA, 0));
  REQUIRE(again);
  Sink s2;
  REQUIRE(again->Start(&s2));
  CHECK(r.hid->Opened() == 15);
  r.hid->Port(kSerialA, 0)->Push(R80(0, Item(ImuFrame(5))));
  REQUIRE(WaitFor([&] { return s2.Count() == 1; }));
  again->Stop();
  b0->Stop();
  CHECK(sb.Count() == 2);
}

TEST_CASE("doorman provider: a source opened before the error does not start; no interface opens") {
  Rig r;
  r.hid->AddDongle(kSerialA);
  auto a = r.p->Open(Key(kSerialA, 0));
  auto late = r.p->Open(Key(kSerialA, 1));
  Sink sa, sl;
  REQUIRE(a->Start(&sa));
  r.hid->Port(kSerialA, 1)->Fail();
  REQUIRE(WaitFor([&] { return a->Done(); }));
  CHECK_FALSE(late->Start(&sl));
  CHECK(late->Done());
  a->Stop();
  late->Stop();

  Rig q;
  q.hid->AddDongle(kSerialB);
  for (int i = 0; i < 5; i++) q.hid->closed_paths.insert(std::string(kSerialB) + "-" + std::to_string(i));
  auto b = q.p->Open(Key(kSerialB, 2));
  REQUIRE(b);
  CHECK_FALSE(b->Start(&sl));
  CHECK(b->Done());
}

TEST_CASE("doorman provider: a source stops from inside its sink; the last source restarts the reader") {
  Rig r;
  r.hid->AddDongle(kSerialA);
  auto a = r.p->Open(Key(kSerialA, 0));
  auto b = r.p->Open(Key(kSerialA, 0));
  struct StopSink : ImuSink {
    ImuSource *self = nullptr;
    std::atomic<int> n{0};
    void OnImu(const std::string &, const ImuSample &) override {
      n++;
      self->Stop();
    }
  } sa, sb;
  sa.self = a.get();
  sb.self = b.get();
  REQUIRE(a->Start(&sa));
  REQUIRE(b->Start(&sb));
  r.hid->Port(kSerialA, 0)->Push(R80(0, Cat({Item(ImuFrame(1)), Item(ImuFrame(2))})));
  REQUIRE(WaitFor([&] { return a->Done() && b->Done(); }));
  CHECK(sa.n == 1);
  CHECK(sb.n == 1);
  a.reset();
  b.reset();

  auto c = r.p->Open(Key(kSerialA, 0));
  Sink sc;
  REQUIRE(c->Start(&sc));
  CHECK(r.hid->Opened() == 10);
  r.hid->Port(kSerialA, 0)->Push(R80(0, Item(ImuFrame(3))));
  REQUIRE(WaitFor([&] { return sc.Count() == 1; }));
  c->Stop();
  CHECK(c->Done());
}
