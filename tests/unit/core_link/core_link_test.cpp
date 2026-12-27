#include <cmath>
#include <string>

#include "core/link/protocol.h"
#include "third_party/doctest/doctest.h"

using namespace lhsync;

TEST_CASE("line kinds") {
  CHECK(KindOf("H QuestLHSync 1") == LineKind::Hello);
  CHECK(KindOf("C 10 x") == LineKind::Calibration);
  CHECK(KindOf("F 0 1 2 3 -1") == LineKind::Frame);
  CHECK(KindOf("P 1 2") == LineKind::Ping);
  CHECK(KindOf("Q 1 2 3") == LineKind::Pong);
  CHECK(KindOf("T x") == LineKind::Text);
  CHECK(KindOf("I x") == LineKind::Info);
  CHECK(KindOf("W x") == LineKind::Warning);
  CHECK(KindOf("E x") == LineKind::Error);
  CHECK(KindOf("Z x") == LineKind::Unknown);
  CHECK(KindOf("QLHS 1") == LineKind::Unknown);
  CHECK(KindOf("F") == LineKind::Unknown);
  CHECK(KindOf("") == LineKind::Unknown);
}

TEST_CASE("discovery reply") {
  DiscoveryReply r;
  REQUIRE(ParseDiscoveryReply("QLHS 1 LHR-00000001 47280 Quest_Pro capturing peers=192.168.1.20,192.168.1.21 part=2.0.0",
                              r));
  CHECK(r.version == 1);
  CHECK(r.serial == "LHR-00000001");
  CHECK(r.tcp_port == 47280);
  CHECK(r.model == "Quest Pro");
  CHECK(r.state == "capturing");
  CHECK(r.has_peers);
  REQUIRE(r.peers.size() == 2);
  CHECK(r.peers[1] == "192.168.1.21");
  CHECK(r.part == "2.0.0");
  DiscoveryReply back;
  REQUIRE(ParseDiscoveryReply(FormatDiscoveryReply(r), back));
  CHECK(FormatDiscoveryReply(back) == FormatDiscoveryReply(r));
  CHECK(back.model == r.model);
  CHECK(back.peers == r.peers);

  DiscoveryReply old;
  REQUIRE(ParseDiscoveryReply("QLHS 1 LHR-00000002 0", old));  // reply without model and state
  CHECK(old.tcp_port == 47280);
  CHECK(old.model.empty());
  CHECK(!old.has_peers);

  DiscoveryReply none;
  REQUIRE(ParseDiscoveryReply("QLHS 1 LHR-00000003 47280 Steam_Frame idle peers=-", none));
  CHECK(none.has_peers);
  CHECK(none.peers.empty());

  CHECK(!ParseDiscoveryReply("QLHS?", r));
  CHECK(!ParseDiscoveryReply("QLHS x LHR-00000001 47280", r));
  CHECK(!ParseDiscoveryReply("QLHS 1 LHR-00000001", r));
  CHECK(!ParseDiscoveryReply("HELLO 1 a 2", r));
}

TEST_CASE("hello") {
  LinkHello h;
  REQUIRE(ParseHello("H QuestLHSync 1 serial=LHR-00000001 model=Quest_3 fw=v78_1 module=1.28 unknown=1 codename=eureka",
                     h));
  CHECK(h.version == 1);
  CHECK(h.serial == "LHR-00000001");
  CHECK(h.model == "Quest 3");
  CHECK(h.fw == "v78 1");
  CHECK(h.module == "1.28");
  CHECK(h.codename == "eureka");
  CHECK(h.part.empty());
  CHECK_FALSE(h.update);
  LinkHello back;
  REQUIRE(ParseHello(FormatHello(h), back));
  CHECK(FormatHello(back) == FormatHello(h));
  CHECK(!ParseHello("H Other 1 serial=x", h));
  CHECK(!ParseHello("H QuestLHSync", h));
  CHECK(!ParseHello("H QuestLHSync one", h));
}

TEST_CASE("hello: a part that updates itself") {
  LinkHello h;
  REQUIRE(ParseHello("H QuestLHSync 1 serial=a model=Steam_Frame fw= module=v2.1.0 part=2.1.0 update=1", h));
  CHECK(h.update);
  CHECK(FormatHello(h) == "H QuestLHSync 1 serial=a model=Steam_Frame module=v2.1.0 part=2.1.0 update=1");
  REQUIRE(ParseHello("H QuestLHSync 1 serial=a update=0", h));
  CHECK_FALSE(h.update);
}

TEST_CASE("hello: the part version") {
  LinkHello h;
  REQUIRE(ParseHello("H QuestLHSync 1 serial=a model=Quest_Pro fw=1 module=v2.0.0 part=2.0.0", h));
  CHECK(HelloPartVersion(h) == "2.0.0");
  // A QuestLHSync 1.x part: no part=.
  REQUIRE(ParseHello("H QuestLHSync 1 serial=a model=Quest_Pro fw=1 module=v1.26", h));
  CHECK(HelloPartVersion(h) == "1.26");
  REQUIRE(ParseHello("H QuestLHSync 1 serial=a model=Quest_Pro fw=1 module=1.28", h));
  CHECK(HelloPartVersion(h) == "1.28");
  REQUIRE(ParseHello("H QuestLHSync 1 serial=a", h));
  CHECK(HelloPartVersion(h).empty());
}

TEST_CASE("calibration header") {
  CalibrationHeader c;
  REQUIRE(ParseCalibrationHeader("C 1234 meta/seacliff", c));
  CHECK(c.len == 1234);
  CHECK(c.name == "meta/seacliff");
  CalibrationHeader back;
  REQUIRE(ParseCalibrationHeader(FormatCalibrationHeader(c), back));
  CHECK(back.len == c.len);
  CHECK(back.name == c.name);
  REQUIRE(ParseCalibrationHeader("C 5", c));
  CHECK(c.name.empty());
  CHECK(!ParseCalibrationHeader("C 0 x", c));
  CHECK(!ParseCalibrationHeader("C -3 x", c));
  CHECK(!ParseCalibrationHeader("C 67108864 x", c));
  CHECK(!ParseCalibrationHeader("C abc", c));
}

TEST_CASE("camera frame") {
  CameraFrame f;
  REQUIRE(ParseFrame("F 2 1043 123456789012 412 2 3205 2401 14 255 1002 333 3 180", f));
  CHECK(f.cam == 2);
  CHECK(f.seq == 1043);
  CHECK(f.t_us == 123456789012LL);
  CHECK(f.mean10 == 412);
  CHECK(f.nblobs == 2);
  REQUIRE(f.spots.size() == 2);
  CHECK(f.spots[0].x10 == 3205);
  CHECK(f.spots[1].peak == 180);
  CHECK(FormatFrame(f) == "F 2 1043 123456789012 412 2 3205 2401 14 255 1002 333 3 180");

  REQUIRE(ParseFrame("F 1 7 1000 300 -1", f));  // not a short frame
  CHECK(f.nblobs == -1);
  CHECK(f.spots.empty());

  REQUIRE(ParseFrame("F 1 7 1000 300 3 10 20 5 250 11 21", f));  // the line ends inside the second spot
  CHECK(f.nblobs == 3);
  CHECK(f.spots.size() == 1);

  CHECK(!ParseFrame("F 1 7 1000", f));
  CHECK(!ParseFrame("F x 7 1000 300 0", f));
  CHECK(!ParseFrame("G 1 7 1000 300 0", f));
}

TEST_CASE("clock round trip") {
  ClockPing p;
  REQUIRE(ParsePing("P 17 1234567890123", p));
  CHECK(p.seq == 17);
  CHECK(p.pc_ns == 1234567890123LL);
  CHECK(FormatPing(p) == "P 17 1234567890123");
  ClockPong q;
  REQUIRE(ParsePong("Q 17 1234567890123 98765432100", q));
  CHECK(q.mono_ns == 98765432100LL);
  CHECK(FormatPong(q) == "Q 17 1234567890123 98765432100");
  CHECK(!ParsePing("P 17", p));
  CHECK(!ParsePing("P -1 5", p));
  CHECK(!ParsePong("Q 1 2", q));
  CHECK(!ParsePong("Q 1 2 x", q));
}

TEST_CASE("headset messages") {
  HeadsetMessage m;
  REQUIRE(ParseMessage("E driver_missing the lhsync_frame driver is not registered", m));
  CHECK(m.kind == LineKind::Error);
  CHECK(m.code == "driver_missing");
  CHECK(m.text == "the lhsync_frame driver is not registered");
  REQUIRE(ParseMessage("E camera open failed", m));
  CHECK(m.code.empty());
  CHECK(m.text == "camera open failed");
  REQUIRE(ParseMessage("I capture started", m));
  CHECK(m.kind == LineKind::Info);
  REQUIRE(ParseMessage("W low light", m));
  CHECK(m.kind == LineKind::Warning);
  REQUIRE(ParseMessage("T 12 34", m));
  CHECK(m.kind == LineKind::Text);
  CHECK(!ParseMessage("F 1 2 3 4 5", m));
  CHECK(!ParseMessage("X y", m));
}

TEST_CASE("value encoding") {
  CHECK(EncodeValue("Quest Pro 2") == "Quest_Pro_2");
  CHECK(DecodeValue("Quest_Pro_2") == "Quest Pro 2");
}

namespace {

// Key 00 01 .. 1f and nonce a0 a1 .. af: the reference codes below were computed with another HMAC-SHA-256.
RelayKey TestKey() {
  RelayKey k;
  for (size_t i = 0; i < k.size(); i++) k[i] = (uint8_t)i;
  return k;
}
const char kTestNonce[] = "a0a1a2a3a4a5a6a7a8a9aaabacadaeaf";

}  // namespace

TEST_CASE("hello: the relay fields") {
  LinkHello h;
  REQUIRE(ParseHello("H QuestLHSync 1 serial=S model=M fw=F module=v2.1.0 part=2.1.0", h));
  CHECK(h.input == -1);
  CHECK(h.nonce.empty());
  REQUIRE(ParseHello("H QuestLHSync 1 serial=S model=M part=2.1.0 input=0", h));
  CHECK(h.input == 0);
  REQUIRE(ParseHello(std::string("H QuestLHSync 1 serial=S model=M part=2.1.0 input=1 nonce=") + kTestNonce, h));
  CHECK(h.input == 1);
  CHECK(h.nonce == kTestNonce);
  LinkHello back;
  REQUIRE(ParseHello(FormatHello(h), back));
  CHECK(back.input == 1);
  CHECK(back.nonce == kTestNonce);
  LinkHello plain;
  plain.serial = "S";
  CHECK(FormatHello(plain).find("input") == std::string::npos);
  CHECK(FormatHello(plain).find("nonce") == std::string::npos);
  CHECK(KindOf("K 1") == LineKind::Relay);
}

TEST_CASE("relay: the code of a line") {
  RelayKey key = TestKey();
  CHECK(RelayCode(key, kTestNonce, 0, "K") == "f3aad3d61f43d393");
  CHECK(RelayCode(key, kTestNonce, 258, "D 1") == "e56cbeb7fe586302");
  CHECK(SignRelayLine(key, kTestNonce, 0, "K") == "K f3aad3d61f43d393");
  CHECK(RelayCode(key, "a0a1", 0, "K").empty());  // not a nonce
  CHECK(ValidRelayNonce(kTestNonce));
  CHECK_FALSE(ValidRelayNonce(""));
  CHECK_FALSE(ValidRelayNonce("a0a1a2a3a4a5a6a7a8a9aaabacadaea"));
  CHECK_FALSE(ValidRelayNonce("g0a1a2a3a4a5a6a7a8a9aaabacadaeaf"));

  std::string text;
  REQUIRE(CheckRelayLine(key, kTestNonce, 258, "D 1 e56cbeb7fe586302", &text));
  CHECK(text == "D 1");
  CHECK_FALSE(CheckRelayLine(key, kTestNonce, 257, "D 1 e56cbeb7fe586302", &text));  // another counter
  CHECK_FALSE(CheckRelayLine(key, kTestNonce, 258, "D 0 e56cbeb7fe586302", &text));  // another text
  CHECK_FALSE(CheckRelayLine(key, kTestNonce, 258, "D 1 e56cbeb7fe586303", &text));  // another code
  CHECK_FALSE(CheckRelayLine(key, kTestNonce, 258, "D 1", &text));                   // no code
  CHECK_FALSE(CheckRelayLine(key, "00a1a2a3a4a5a6a7a8a9aaabacadaeaf", 258, "D 1 e56cbeb7fe586302", &text));
  RelayKey other = key;
  other[31] ^= 1;
  CHECK_FALSE(CheckRelayLine(other, kTestNonce, 258, "D 1 e56cbeb7fe586302", &text));
}

TEST_CASE("relay: head, hand and release lines") {
  std::string head = FormatRelayHead(V3{0.1, 1.65, -0.25}, Quat{0.5, -0.5, 0.5, 0.5});
  CHECK(head == "M 0.1000 1.6500 -0.2500 0.50000 -0.50000 0.50000 0.50000");
  V3 p;
  Quat q;
  REQUIRE(ParseRelayHead(head, p, q));
  CHECK(p.y == doctest::Approx(1.65));
  CHECK(q.x == doctest::Approx(-0.5));
  CHECK_FALSE(ParseRelayHead("M 0 0 0 1 0 0", p, q));
  CHECK_FALSE(ParseRelayHead(head + " 1", p, q));

  RelayHand h;
  h.hand = 1;
  h.p = V3{-0.2, 1.1, 0.35};
  h.q = Quat{1, 0, 0, 0};
  h.buttons = kRelaySystem | kRelayTrigger | kRelayTrackpadTouch;
  h.trigger = 0.75f;
  h.grip = 0.5f;
  h.stick_x = -1;
  h.stick_y = 0.25f;
  h.pad_x = 0.125f;
  h.pad_y = -0.5f;
  h.battery = 0.82f;
  std::string line = FormatRelayHand(h);
  CHECK(line ==
        "X 1 -0.2000 1.1000 0.3500 1.00000 0.00000 0.00000 0.00000 97 0.750 0.500 -1.000 0.250 0.125 -0.500 0.82");
  RelayHand back;
  REQUIRE(ParseRelayHand(line, back));
  CHECK(back.hand == 1);
  CHECK(back.p.z == doctest::Approx(0.35));
  CHECK(back.buttons == 97u);
  CHECK(back.trigger == doctest::Approx(0.75f));
  CHECK(back.pad_y == doctest::Approx(-0.5f));
  CHECK(back.battery == doctest::Approx(0.82f));
  CHECK_FALSE(ParseRelayHand("X 2 0 0 0 1 0 0 0 0 0 0 0 0 0 0 -1", back));  // hand 2
  CHECK_FALSE(ParseRelayHand("X 0 0 0 0 1 0 0 0 0 0 0 0 0 0 0", back));     // a field short
  CHECK_FALSE(ParseRelayHand(line + " x", back));

  CHECK(FormatRelayRelease(0) == "D 0");
  CHECK(FormatRelayRelease(1) == "D 1");
  int hand = -1;
  REQUIRE(ParseRelayRelease("D 1", hand));
  CHECK(hand == 1);
  CHECK_FALSE(ParseRelayRelease("D 2", hand));

  bool accepted = false;
  REQUIRE(ParseRelayReply("K 1", &accepted));
  CHECK(accepted);
  REQUIRE(ParseRelayReply("K 0", &accepted));
  CHECK_FALSE(accepted);
  CHECK_FALSE(ParseRelayReply("K", &accepted));
  CHECK_FALSE(ParseRelayReply("K 2", &accepted));

  std::string nonce;
  CHECK(KindOf(std::string("N ") + kTestNonce) == LineKind::RelayNonce);
  REQUIRE(ParseRelayNonce(std::string("N ") + kTestNonce, &nonce));
  CHECK(nonce == kTestNonce);
  CHECK_FALSE(ParseRelayNonce("N a0a1", &nonce));
  CHECK_FALSE(ParseRelayNonce(std::string("N ") + kTestNonce + "00", &nonce));
  CHECK_FALSE(ParseRelayNonce(std::string("N  ") + kTestNonce, &nonce));
  CHECK_FALSE(ParseRelayNonce(std::string("K ") + kTestNonce, &nonce));
}

TEST_CASE("relay: the numbers of a line do not follow the C locale") {
  // Rounding, a negative value that rounds to zero, values that are not numbers.
  CHECK(FormatRelayHead(V3{0.00004, -0.00004, 12345.67891}, Quat{1, -1e-9, 0.123456, -0.999996}) ==
        "M 0.0000 0.0000 12345.6789 1.00000 0.00000 0.12346 -1.00000");
  CHECK(FormatRelayHead(V3{std::nan(""), HUGE_VAL, -HUGE_VAL}, Quat{}) ==
        "M 0.0000 0.0000 0.0000 1.00000 0.00000 0.00000 0.00000");
  V3 p;
  Quat q;
  REQUIRE(ParseRelayHead("M 1 -2.5 +0.25 1 0 0 0", p, q));
  CHECK(p.x == 1);
  CHECK(p.y == -2.5);
  CHECK(p.z == 0.25);
  for (const char *bad : {"M 1,5 0 0 1 0 0 0", "M 1e3 0 0 1 0 0 0", "M . 0 0 1 0 0 0", "M nan 0 0 1 0 0 0",
                          "M 0x10 0 0 1 0 0 0", "M 1.2.3 0 0 1 0 0 0", "M - 0 0 1 0 0 0"})
    CHECK_MESSAGE(!ParseRelayHead(bad, p, q), bad);
}

TEST_CASE("names with _: a headset has one id, a codename stays as the manifest has it") {
  LinkHello h;
  REQUIRE(ParseHello("H QuestLHSync 1 serial=AB_12 model=Example_One fw=1 module=v1 part=1 codename=ex_one", h));
  DiscoveryReply r;
  REQUIRE(ParseDiscoveryReply("QLHS 1 AB_12 47280 Example_One idle part=1 peers=-", r));
  CHECK(r.serial == h.serial);
  CHECK(r.model == h.model);
  CHECK(h.model == "Example One");
  CHECK(h.codename == "ex_one");
}
