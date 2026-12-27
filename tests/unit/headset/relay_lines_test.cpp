// The relay line checks of lhsyncd (headsets/common/relay_lines.c) against FIPS 180-4, RFC 4231 and the PC's
// functions of the same lines (core/link/protocol.h).
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>

#include "core/link/protocol.h"
#include "headsets/common/link_lines.h"
#include "headsets/common/relay_lines.h"
#include "third_party/doctest/doctest.h"

using namespace lhsync;

namespace {

std::string Hex(const unsigned char *b, size_t n) {
  std::string s(2 * n + 1, '\0');
  rl_hex(b, n, &s[0]);
  s.resize(2 * n);
  return s;
}

std::string Hash(const std::string &s) {
  unsigned char d[32];
  rl_sha256(s.data(), s.size(), d);
  return Hex(d, 32);
}

std::string Mac(const std::string &key, const std::string &a, const std::string &b = std::string()) {
  unsigned char d[32];
  const void *parts[2] = {a.data(), b.data()};
  size_t lens[2] = {a.size(), b.size()};
  rl_hmac((const unsigned char *)key.data(), key.size(), parts, lens, 2, d);
  return Hex(d, 32);
}

// Key 00 01 .. 1f and nonce a0 a1 .. af, as in the PC's test of the same codes.
struct Fixture {
  unsigned char key[RL_KEY_BYTES], nonce[RL_NONCE_BYTES];
  RelayKey pc_key;
  std::string nonce_hex;
  Fixture() {
    for (int i = 0; i < RL_KEY_BYTES; i++) pc_key[(size_t)i] = key[i] = (unsigned char)i;
    for (int i = 0; i < RL_NONCE_BYTES; i++) nonce[i] = (unsigned char)(0xa0 + i);
    nonce_hex = Hex(nonce, RL_NONCE_BYTES);
  }
  std::string Code(unsigned long long counter, const std::string &text) const {
    char c[RL_CODE_DIGITS + 1];
    rl_code(key, nonce, counter, text.data(), text.size(), c);
    return c;
  }
};

}  // namespace

TEST_CASE("relay lines: SHA-256 and HMAC-SHA-256 vectors") {
  CHECK(Hash("") == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
  CHECK(Hash("abc") == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
  CHECK(Hash(std::string(56, 'a')) == "b35439a4ac6f0948b6d6f9e3c6af0f5f590ce20f1bde7090ef7970686ec6738a");
  CHECK(Hash(std::string(1000000, 'a')) == "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
  CHECK(Mac(std::string(20, '\x0b'), "Hi There") ==
        "b0344c61d8db38535ca8afceaf0bf12b881dc200c9833da726e9376c2e32cff7");
  CHECK(Mac("Jefe", "what do ya ", "want for nothing?") ==
        "5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843");
  CHECK(Mac(std::string(131, '\xaa'), "Test Using Larger Than Block-Size Key - Hash Key First") ==
        "60e431591ee0b67f0d8a26aacbf5b77f8e0bc6213728c5140546040f0ee37f54");
}

TEST_CASE("relay lines: hex digits") {
  unsigned char b[3];
  REQUIRE(rl_unhex("0aF1c2", 6, b, 3));
  CHECK(Hex(b, 3) == "0af1c2");
  CHECK_FALSE(rl_unhex("0af1c", 5, b, 3));
  CHECK_FALSE(rl_unhex("0af1c2d3", 8, b, 3));
  CHECK_FALSE(rl_unhex("0af1cx", 6, b, 3));
}

TEST_CASE("relay lines: the code of a line equals the PC's") {
  Fixture f;
  CHECK(f.Code(0, "K") == "f3aad3d61f43d393");
  CHECK(f.Code(258, "D 1") == "e56cbeb7fe586302");
  RelayHand h;
  h.hand = 1;
  h.p = V3{-0.2, 1.1, 0.35};
  h.buttons = kRelayTrigger;
  h.trigger = 1;
  for (unsigned long long counter : {0ull, 1ull, 255ull, 256ull, 0x0102030405060708ull}) {
    for (const std::string &text : {std::string("K"), FormatRelayHead(V3{0, 1.7, 0}, Quat{}), FormatRelayHand(h),
                                    FormatRelayRelease(0)}) {
      CHECK(f.Code(counter, text) == RelayCode(f.pc_key, f.nonce_hex, counter, text));
      std::string line = SignRelayLine(f.pc_key, f.nonce_hex, counter, text);
      CHECK(rl_check(f.key, f.nonce, counter, line.data(), line.size()) == (int)text.size());
      CHECK(rl_check(f.key, f.nonce, counter + 1, line.data(), line.size()) == -1);
    }
  }
}

TEST_CASE("relay lines: a line with another key, nonce, text or code is refused") {
  Fixture f;
  std::string line = "D 1 e56cbeb7fe586302";
  REQUIRE(rl_check(f.key, f.nonce, 258, line.data(), line.size()) == 3);
  unsigned char key[RL_KEY_BYTES], nonce[RL_NONCE_BYTES];
  memcpy(key, f.key, sizeof key);
  key[0] ^= 0x80;
  CHECK(rl_check(key, f.nonce, 258, line.data(), line.size()) == -1);
  memcpy(nonce, f.nonce, sizeof nonce);
  nonce[15] ^= 1;
  CHECK(rl_check(f.key, nonce, 258, line.data(), line.size()) == -1);
  for (const char *bad : {"D 0 e56cbeb7fe586302", "D 1 e56cbeb7fe586303", "D 1  e56cbeb7fe58630", "D 1", "",
                          "e56cbeb7fe586302", " e56cbeb7fe586302", "D 1 E56CBEB7FE586302"})
    CHECK(rl_check(f.key, f.nonce, 258, bad, strlen(bad)) == -1);
}

TEST_CASE("relay lines: the key file") {
  namespace fs = std::filesystem;
  fs::path dir = fs::temp_directory_path() / "lhsync_relay_lines_test";
  fs::create_directories(dir);
  std::string path = (dir / "relay.key").string();
  const std::string hex = "000102030405060708090a0b0c0d0e0f101112131415161718191A1B1C1D1E1F";
  auto write = [&](const std::string &text) {
    std::ofstream o(path, std::ios::binary | std::ios::trunc);
    o << text;
  };
  unsigned char key[RL_KEY_BYTES];
  Fixture f;
  write(hex + "\n");
  REQUIRE(rl_read_key(path.c_str(), key));
  CHECK(memcmp(key, f.key, sizeof key) == 0);
  write(hex);
  CHECK(rl_read_key(path.c_str(), key));
  write(hex + "\r\n");
  CHECK(rl_read_key(path.c_str(), key));
  write(hex.substr(0, 62) + "\n");
  CHECK_FALSE(rl_read_key(path.c_str(), key));
  write(hex + "00\n");
  CHECK_FALSE(rl_read_key(path.c_str(), key));
  write("g" + hex.substr(1) + "\n");
  CHECK_FALSE(rl_read_key(path.c_str(), key));
  write("");
  CHECK_FALSE(rl_read_key(path.c_str(), key));
  fs::remove(path);
  CHECK_FALSE(rl_read_key(path.c_str(), key));
  std::error_code ec;
  fs::remove_all(dir, ec);
}

TEST_CASE("relay lines: which client lines are relay lines") {
  for (const char *yes : {"K f3aad3d61f43d393", "M 0 0 0 1 0 0 0 x", "X 0", "D 1 x"}) CHECK(rl_is_relay_line(yes));
  for (const char *no : {"K", "P 1 2", "R update", "", "KK 1", "Q 1 2 3", "k 1"}) CHECK_FALSE(rl_is_relay_line(no));
}

TEST_CASE("link lines: the hello's relay fields") {
  ll_identity id{};
  id.serial = "LHB-00000001";
  id.model = "Test_Headset";
  id.fw = "1";
  id.module = "v2.1.0";
  id.part = "2.1.0";
  char b[512];
  ll_hello(b, sizeof b, &id, 0, nullptr);
  const std::string hello = "H QuestLHSync 1 serial=LHB-00000001 model=Test_Headset fw=1 module=v2.1.0 part=2.1.0";
  CHECK(std::string(b) == hello + " input=0\n");
  ll_hello(b, sizeof b, &id, 1, "a0a1a2a3a4a5a6a7a8a9aaabacadaeaf");
  CHECK(std::string(b) == hello + " input=1 nonce=a0a1a2a3a4a5a6a7a8a9aaabacadaeaf\n");
  LinkHello h;
  REQUIRE(ParseHello(std::string(b, strlen(b) - 1), h));
  CHECK(h.input == 1);
  CHECK(h.nonce == "a0a1a2a3a4a5a6a7a8a9aaabacadaeaf");
  id.update = 1;
  ll_hello(b, sizeof b, &id, 1, "");
  CHECK(std::string(b) == hello + " update=1 input=1\n");
  CHECK(ll_hello(b, 100, &id, 1, "a0a1a2a3a4a5a6a7a8a9aaabacadaeaf") == -1);
}

namespace {

// A nonce of 16 equal bytes.
struct Nonce {
  unsigned char b[RL_NONCE_BYTES];
  std::string hex;
  explicit Nonce(unsigned char v) {
    for (auto &x : b) x = v;
    hex = Hex(b, RL_NONCE_BYTES);
  }
};

int Take(rl_session &s, const Fixture &f, const std::string &line) {
  return rl_session_line(&s, f.key, line.data(), line.size());
}

}  // namespace

TEST_CASE("relay session: the relay hello, then lines under the connection's nonce") {
  Fixture f;
  Nonce n1(0x11);
  rl_session s;
  rl_session_reset(&s);
  // Without a nonce no line matches.
  CHECK(Take(s, f, SignRelayLine(f.pc_key, n1.hex, 0, "K")) == RL_REFUSED);
  CHECK(Take(s, f, SignRelayLine(f.pc_key, n1.hex, 0, "D 0")) == RL_DROPPED);
  rl_session_nonce(&s, n1.b);

  // A line before the relay hello is counted and not passed on.
  CHECK(Take(s, f, SignRelayLine(f.pc_key, n1.hex, 0, "D 0")) == RL_NOTHING);
  CHECK(s.proven == 0);
  // The hello of another key, of another counter and of another nonce.
  RelayKey other = f.pc_key;
  other[5] ^= 1;
  CHECK(Take(s, f, SignRelayLine(other, n1.hex, 1, "K")) == RL_REFUSED);
  CHECK(Take(s, f, SignRelayLine(f.pc_key, n1.hex, 0, "K")) == RL_REFUSED);
  CHECK(Take(s, f, SignRelayLine(f.pc_key, Nonce(0x12).hex, 1, "K")) == RL_REFUSED);
  CHECK(s.proven == 0);
  CHECK(Take(s, f, SignRelayLine(f.pc_key, n1.hex, 1, "K")) == RL_PROVEN);
  CHECK(s.proven == 1);
  CHECK(Take(s, f, SignRelayLine(f.pc_key, n1.hex, 2, "K")) == RL_NOTHING);  // a second hello

  std::string line = SignRelayLine(f.pc_key, n1.hex, 3, "D 1");
  CHECK(Take(s, f, line) == 3);
  CHECK(Take(s, f, line) == RL_DROPPED);  // the same line again
  CHECK(Take(s, f, SignRelayLine(f.pc_key, n1.hex, 5, "D 1")) == RL_DROPPED);  // a counter ahead
  CHECK(Take(s, f, SignRelayLine(other, n1.hex, 4, "D 1")) == RL_DROPPED);
  std::string head = FormatRelayHead(V3{0, 1.7, 0}, Quat{});
  CHECK(Take(s, f, SignRelayLine(f.pc_key, n1.hex, 4, head)) == (int)head.size());
}

TEST_CASE("relay session: a line is taken under the newest nonce and the one before it") {
  Fixture f;
  Nonce n1(0x11), n2(0x22), n3(0x33);
  rl_session s;
  rl_session_reset(&s);
  rl_session_nonce(&s, n1.b);
  REQUIRE(Take(s, f, SignRelayLine(f.pc_key, n1.hex, 0, "K")) == RL_PROVEN);
  REQUIRE(Take(s, f, SignRelayLine(f.pc_key, n1.hex, 1, "D 0")) == 3);

  // A new nonce: its counter starts at 0; the nonce before it keeps its counter.
  rl_session_nonce(&s, n2.b);
  CHECK(s.nonces == 2);
  CHECK(Take(s, f, SignRelayLine(f.pc_key, n1.hex, 2, "D 0")) == 3);
  CHECK(Take(s, f, SignRelayLine(f.pc_key, n2.hex, 0, "D 1")) == 3);
  CHECK(Take(s, f, SignRelayLine(f.pc_key, n1.hex, 3, "D 0")) == 3);
  CHECK(Take(s, f, SignRelayLine(f.pc_key, n2.hex, 1, "D 1")) == 3);
  CHECK(Take(s, f, SignRelayLine(f.pc_key, n2.hex, 1, "D 1")) == RL_DROPPED);  // a line again
  CHECK(Take(s, f, SignRelayLine(f.pc_key, n1.hex, 1, "D 0")) == RL_DROPPED);  // an earlier line again

  // The next nonce: the first one ends; a line recorded under it is not taken at any counter.
  rl_session_nonce(&s, n3.b);
  for (unsigned long long c = 0; c < 8; c++) CHECK(Take(s, f, SignRelayLine(f.pc_key, n1.hex, c, "D 0")) == RL_DROPPED);
  CHECK(Take(s, f, SignRelayLine(f.pc_key, n1.hex, 0, "K")) == RL_REFUSED);
  CHECK(Take(s, f, SignRelayLine(f.pc_key, n2.hex, 2, "D 1")) == 3);
  CHECK(Take(s, f, SignRelayLine(f.pc_key, n3.hex, 0, "D 1")) == 3);
  CHECK(s.proven == 1);

  // A new connection starts without nonces and without the proof.
  rl_session_reset(&s);
  CHECK(s.proven == 0);
  CHECK(s.nonces == 0);
  rl_session_nonce(&s, n3.b);
  CHECK(Take(s, f, SignRelayLine(f.pc_key, n3.hex, 1, "D 1")) == RL_DROPPED);
  CHECK(Take(s, f, SignRelayLine(f.pc_key, n3.hex, 0, "D 1")) == RL_NOTHING);
}
