// The controller relay: the link's relay hello with a FakeHeadset on loopback, and the lines ControllerRelay sends for
// a FakeHost's hands.
#include <atomic>
#include <cmath>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "core/engine/engine.h"
#include "core/util/sha256.h"
#include "service/controller_relay.h"
#include "service/headset_link.h"
#include "service/relay_key.h"
#include "tests/unit/service/test_util.h"
#include "third_party/doctest/doctest.h"
#include "tools/fake_headset/fake_headset.h"
#include "tools/fake_host/fake_host.h"

using namespace lhsync;
using namespace lhsync::service_test;
using fake_host::FakeHost;
using fakeheadset::FakeHeadset;
using fakeheadset::FakeHeadsetConfig;

namespace {

const char kNonce[] = "a0a1a2a3a4a5a6a7a8a9aaabacadaeaf";

struct Events : EventSink {
  std::mutex m;
  std::vector<std::string> lines;
  void OnEvent(const Event &e) override {
    std::lock_guard<std::mutex> g(m);
    lines.push_back(FormatEvent(e));
  }
  bool Has(const std::string &start) {
    std::lock_guard<std::mutex> g(m);
    for (const std::string &l : lines)
      if (l.rfind(start, 0) == 0) return true;
    return false;
  }
};

RelayKey Key(uint8_t first) {
  RelayKey k;
  for (size_t i = 0; i < k.size(); i++) k[i] = (uint8_t)(first + i);
  return k;
}

bool WaitUntil(const std::function<bool()> &pred, double timeout_s = 8) {
  double until = platform::MonotonicSeconds() + timeout_s;
  while (platform::MonotonicSeconds() < until) {
    if (pred()) return true;
    platform::SleepMs(5);
  }
  return pred();
}

// A headset whose hello says `input`, and a link that searches it.
struct Rig {
  Events events;
  FakeHeadset hs;
  Engine engine;
  std::unique_ptr<HeadsetLink> link;

  Rig(int input, const RelayKey *headset_key) : engine(Engine::Config(), events) {
    FakeHeadsetConfig c;
    c.serial = kHeadsetSerial;
    c.model = "Model Two";
    c.part = "2.1.0";
    c.input = input;
    if (input == 1) c.nonce = kNonce;
    if (headset_key) c.relay_key = ToHex(headset_key->data(), headset_key->size());
    std::string err;
    REQUIRE_MESSAGE(hs.Start(c, &err), err);
    LinkConfig lc;
    lc.udp_port = hs.udp_port();
    lc.targets = {"127.0.0.1:" + std::to_string(hs.udp_port())};
    lc.reply_window_s = 0.3;
    link = std::make_unique<HeadsetLink>(lc, engine, events);
  }
  void Go() {
    link->Start();
    link->SetWanted(true);
  }
  LinkRelay relay() { return link->Status().relay; }
  bool Hello() { return link->Status().hello; }
  std::vector<std::string> Lines(char kind) {
    std::vector<std::string> out;
    for (const std::string &l : hs.relay_lines())
      if (!l.empty() && l[0] == kind) out.push_back(l);
    return out;
  }
};

}  // namespace

TEST_CASE("relay key: a new key is written once and read back") {
  std::string dir = TempDir("relay_key");
  RelayKey a{}, b{}, c{};
  CHECK_FALSE(LoadRelayKey(dir, a));
  REQUIRE(EnsureRelayKey(dir, a));
  std::string text;
  REQUIRE(ReadFile(JoinPath(dir, kRelayKeyFile), text));
  CHECK(text.size() == 65);
  CHECK(text.back() == '\n');
  CHECK(text.substr(0, 64) == ToHex(a.data(), a.size()));
  REQUIRE(EnsureRelayKey(dir, b));
  CHECK(a == b);
  REQUIRE(LoadRelayKey(dir, c));
  CHECK(a == c);
  bool varied = false;
  for (size_t i = 1; i < a.size(); i++) varied = varied || a[i] != a[0];
  CHECK(varied);
  // Another text in the file: no key; EnsureRelayKey writes a new one.
  REQUIRE(WriteFileAtomic(JoinPath(dir, kRelayKeyFile), "abc\n"));
  CHECK_FALSE(LoadRelayKey(dir, c));
  REQUIRE(EnsureRelayKey(dir, c));
  CHECK(c != a);
}

TEST_CASE("link relay: the relay hello goes to a part with a key while relay lines are wanted") {
  RelayKey key = Key(1);
  SUBCASE("no input field: no relay hello") {
    Rig r(-1, &key);
    r.link->SetRelay(true, &key);
    r.Go();
    REQUIRE(WaitUntil([&] { return r.Hello(); }));
    platform::SleepMs(400);
    CHECK(r.relay() == LinkRelay::None);
    CHECK(r.hs.relay_lines().empty());
    CHECK_FALSE(r.link->SendRelay("D 0"));
  }
  SUBCASE("input=0: the part holds no key") {
    Rig r(0, nullptr);
    r.link->SetRelay(true, &key);
    r.Go();
    REQUIRE(WaitUntil([&] { return r.Hello(); }));
    platform::SleepMs(400);
    CHECK(r.relay() == LinkRelay::NoKey);
    CHECK(r.hs.relay_lines().empty());
    CHECK(r.hs.relay_refused() == 0);
  }
  SUBCASE("not wanted, then wanted: the hello follows; lines go out after K 1") {
    Rig r(1, &key);
    r.Go();
    REQUIRE(WaitUntil([&] { return r.Hello(); }));
    platform::SleepMs(400);
    CHECK(r.relay() == LinkRelay::Offered);
    CHECK(r.hs.relay_lines().empty());
    CHECK_FALSE(r.link->SendRelay("D 0"));
    r.link->SetRelay(true, &key);
    REQUIRE(WaitUntil([&] { return r.relay() == LinkRelay::Ready; }));
    CHECK(WaitUntil([&] { return r.events.Has("link.relay id="); }));  // goes out after the status
    CHECK(r.link->SendRelay("D 0"));
    CHECK(r.link->SendRelay("D 1"));
    REQUIRE(WaitUntil([&] { return r.hs.relay_lines().size() == 3; }));
    CHECK(r.hs.relay_lines() == std::vector<std::string>{"K", "D 0", "D 1"});
    CHECK(r.hs.relay_refused() == 0);
    // A new session: a new hello and a new relay hello.
    r.hs.Drop();
    REQUIRE(WaitUntil([&] { return r.hs.connections() >= 2 && r.relay() == LinkRelay::Ready; }, 15));
    CHECK(r.link->SendRelay("D 0"));
    REQUIRE(WaitUntil([&] { return r.hs.relay_lines().size() == 2; }));
    CHECK(r.hs.relay_lines() == std::vector<std::string>{"K", "D 0"});
  }
  SUBCASE("another key: refused") {
    RelayKey other = Key(9);
    Rig r(1, &other);
    r.link->SetRelay(true, &key);
    r.Go();
    REQUIRE(WaitUntil([&] { return r.hs.relay_refused() == 1; }));
    CHECK(r.relay() == LinkRelay::Offered);  // the hello goes out kRelayTries times before the part counts as refusing
    REQUIRE(WaitUntil([&] { return r.relay() == LinkRelay::Refused; }));
    CHECK(r.hs.relay_refused() == kRelayTries);
    CHECK(r.hs.relay_lines().empty());
    CHECK_FALSE(r.link->SendRelay("D 0"));
    platform::SleepMs((int)(kRelayRetryS * 1000) + 300);
    CHECK(r.hs.relay_refused() == kRelayTries);  // no further hello
  }
  SUBCASE("the part's new nonce: lines follow it; a hello refused under an old nonce goes out again") {
    Rig r(1, &key);
    r.link->SetRelay(true, &key);
    r.Go();
    REQUIRE(WaitUntil([&] { return r.relay() == LinkRelay::Ready; }));
    REQUIRE(r.link->SendRelay("D 0"));
    REQUIRE(WaitUntil([&] { return r.hs.relay_lines().size() == 2; }));
    const char *nonces[] = {"b0b1b2b3b4b5b6b7b8b9babbbcbdbebf", "c0c1c2c3c4c5c6c7c8c9cacbcccdcecf",
                            "d0d1d2d3d4d5d6d7d8d9dadbdcdddedf"};
    size_t want = 2;
    for (const char *n : nonces) {
      REQUIRE(r.hs.NewNonce(n));
      platform::SleepMs(200);  // the line reaches the link
      for (int i = 0; i < 3; i++) REQUIRE(r.link->SendRelay(i % 2 ? "D 1" : "D 0"));
      want += 3;
      REQUIRE(WaitUntil([&] { return r.hs.relay_lines().size() == want; }));
    }
    CHECK(r.hs.relay_refused() == 0);
    CHECK(r.hs.relay_dropped() == 0);
    CHECK(r.relay() == LinkRelay::Ready);
  }
}

TEST_CASE("controller relay: head, hand and release lines for the host's hands") {
  RelayKey key = Key(1);
  Rig r(1, &key);
  r.link->SetRelay(true, &key);
  r.Go();
  REQUIRE(WaitUntil([&] { return r.relay() == LinkRelay::Ready; }));

  FakeHost host{fake_host::Script()};
  REQUIRE(host.SetInputCapture(true, nullptr));
  HostHand left, right;
  left.device = 7;
  left.inputs = true;
  left.buttons = kRelaySystem | kRelayTrigger;
  left.trigger = 0.75f;
  left.grip = 0.25f;
  left.stick_x = -0.5f;
  left.pad_y = 0.5f;
  left.battery = 0.9f;
  right.device = 8;
  right.inputs = true;
  host.SetHand(0, left);
  host.SetHand(1, right);

  ControllerRelay relay(host, *r.link);
  Transform x;  // a quarter turn about y, then 1 m along x
  x.active = true;
  x.q = Quat{std::sqrt(0.5), 0, std::sqrt(0.5), 0};
  x.t = V3{1, 0, 0};
  relay.SetTransform(x);

  std::atomic<bool> feed{true}, feed_left{true}, feed_right{true};
  std::thread poses([&] {
    while (feed) {
      relay.OnHeadPose(Quat{1, 0, 0, 0}, V3{0.1, 1.7, 0.2});
      if (feed_left) relay.OnDevicePose(7, V3{0.3, 1.2, -0.4}, Quat{1, 0, 0, 0});
      if (feed_right) relay.OnDevicePose(8, V3{-0.3, 1.0, -0.5}, Quat{0, 1, 0, 0});
      relay.OnDevicePose(9, V3{9, 9, 9}, Quat{1, 0, 0, 0});  // a tracker
      platform::SleepMs(2);
    }
  });

  // Not active: nothing goes out.
  platform::SleepMs(300);
  CHECK(r.Lines('X').empty());
  CHECK(relay.lines() == 0);
  CHECK(relay.hands() == 0);

  relay.SetActive(true);
  double t0 = platform::MonotonicSeconds();
  REQUIRE(WaitUntil([&] { return r.Lines('X').size() >= 40; }));
  double dt = platform::MonotonicSeconds() - t0;
  CHECK(relay.hands() == 2);
  std::vector<std::string> all = r.hs.relay_lines();
  REQUIRE(all.size() > 3);
  CHECK(all[0] == "K");
  CHECK(all[1][0] == 'M');  // the head goes out before the first hand
  V3 hp;
  Quat hq;
  REQUIRE(ParseRelayHead(all[1], hp, hq));
  CHECK(hp.x == doctest::Approx(0.1));  // the head pose is not transformed
  CHECK(hp.y == doctest::Approx(1.7));
  CHECK(hq.w == doctest::Approx(1));
  bool seen[2] = {false, false};
  for (const std::string &l : r.Lines('X')) {
    RelayHand h;
    REQUIRE(ParseRelayHand(l, h));
    seen[h.hand] = true;
    if (h.hand == 0) {
      // (0.3, 1.2, -0.4) turned a quarter about y is (-0.4, 1.2, -0.3); plus (1, 0, 0).
      CHECK(h.p.x == doctest::Approx(0.6).epsilon(0.001));
      CHECK(h.p.y == doctest::Approx(1.2).epsilon(0.001));
      CHECK(h.p.z == doctest::Approx(-0.3).epsilon(0.001));
      CHECK(h.q.w == doctest::Approx(std::sqrt(0.5)).epsilon(0.001));
      CHECK(h.q.y == doctest::Approx(std::sqrt(0.5)).epsilon(0.001));
      CHECK(h.buttons == (kRelaySystem | kRelayTrigger));
      CHECK(h.trigger == doctest::Approx(0.75f));
      CHECK(h.grip == doctest::Approx(0.25f));
      CHECK(h.stick_x == doctest::Approx(-0.5f));
      CHECK(h.pad_y == doctest::Approx(0.5f));
      CHECK(h.battery == doctest::Approx(0.9f));
    } else {
      CHECK(h.buttons == 0u);
      CHECK(h.battery == doctest::Approx(-1.f));
    }
  }
  CHECK(seen[0]);
  CHECK(seen[1]);
  // At most one line per hand every kEveryS.
  CHECK((double)r.Lines('X').size() <= 2 * (dt + 0.3) / ControllerRelay::kEveryS + 4);
  CHECK(r.Lines('D').empty());
  CHECK(r.hs.relay_refused() == 0);

  // The left controller stops posting: its release line follows kReleaseS later.
  feed_left = false;
  REQUIRE(WaitUntil([&] { return r.Lines('D').size() == 1; }));
  CHECK(r.Lines('D')[0] == "D 0");
  REQUIRE(WaitUntil([&] { return relay.hands() == 1; }));
  // The right controller's inputs end (its components are unknown): released too.
  right.inputs = false;
  host.SetHand(1, right);
  REQUIRE(WaitUntil([&] { return r.Lines('D').size() == 2; }));
  CHECK(r.Lines('D')[1] == "D 1");
  REQUIRE(WaitUntil([&] { return relay.hands() == 0; }));

  // Both back; without a transform nothing goes out, and the hands are released.
  feed_left = true;
  right.inputs = true;
  host.SetHand(1, right);
  REQUIRE(WaitUntil([&] { return relay.hands() == 2; }));
  relay.SetTransform(Transform());
  REQUIRE(WaitUntil([&] { return r.Lines('D').size() == 4; }));
  size_t n = r.Lines('X').size();
  platform::SleepMs(300);
  CHECK(r.Lines('X').size() == n);

  // Active again, then switched off: one release line per hand, then nothing.
  relay.SetTransform(x);
  REQUIRE(WaitUntil([&] { return relay.hands() == 2; }));
  relay.SetActive(false);
  REQUIRE(WaitUntil([&] { return r.Lines('D').size() == 6; }));
  uint64_t lines = relay.lines();
  platform::SleepMs(300);
  CHECK(relay.lines() == lines);
  CHECK(r.hs.relay_refused() == 0);
  // Every line but the relay hello.
  CHECK(WaitUntil([&] { return relay.lines() == r.hs.relay_lines().size() - 1; }, 2));

  feed = false;
  poses.join();
  relay.Stop();
}

TEST_CASE("controller relay: no lines to a part that refused the relay hello") {
  RelayKey key = Key(1), other = Key(9);
  Rig r(1, &other);
  r.link->SetRelay(true, &key);
  r.Go();
  REQUIRE(WaitUntil([&] { return r.relay() == LinkRelay::Refused; }));
  FakeHost host{fake_host::Script()};
  REQUIRE(host.SetInputCapture(true, nullptr));
  HostHand left;
  left.device = 7;
  left.inputs = true;
  host.SetHand(0, left);
  ControllerRelay relay(host, *r.link);
  Transform x;
  x.active = true;
  relay.SetTransform(x);
  relay.SetActive(true);
  for (int i = 0; i < 150; i++) {
    relay.OnHeadPose(Quat{1, 0, 0, 0}, V3{0, 1.7, 0});
    relay.OnDevicePose(7, V3{0.3, 1.2, -0.4}, Quat{1, 0, 0, 0});
    platform::SleepMs(2);
  }
  CHECK(relay.lines() == 0);
  CHECK(relay.hands() == 0);
  CHECK(r.hs.relay_lines().empty());
  CHECK(r.hs.relay_refused() == kRelayTries);
  relay.Stop();
}
