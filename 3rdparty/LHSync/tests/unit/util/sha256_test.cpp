// SHA-256 and HMAC-SHA-256 against the vectors of FIPS 180-4 and RFC 4231.
#include <string>

#include "core/util/sha256.h"
#include "third_party/doctest/doctest.h"

using namespace lhsync;

namespace {

std::string Hash(const std::string &s) {
  Sha256Digest d = Sha256(s.data(), s.size());
  return ToHex(d.data(), d.size());
}

std::string Mac(const std::string &key, const std::string &data) {
  Sha256Digest d = HmacSha256(key.data(), key.size(), data.data(), data.size());
  return ToHex(d.data(), d.size());
}

}  // namespace

TEST_CASE("sha256: FIPS 180-4 vectors") {
  CHECK(Hash("") == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
  CHECK(Hash("abc") == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
  CHECK(Hash("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq") ==
        "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
  CHECK(Hash(std::string(1000000, 'a')) == "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
  // Lengths around the block and padding limits.
  CHECK(Hash(std::string(55, 'a')) == "9f4390f8d30c2dd92ec9f095b65e2b9ae9b0a925a5258e241c9f1e910f734318");
  CHECK(Hash(std::string(56, 'a')) == "b35439a4ac6f0948b6d6f9e3c6af0f5f590ce20f1bde7090ef7970686ec6738a");
  CHECK(Hash(std::string(64, 'a')) == "ffe054fe7ae0cb6dc65c3af9b61d5209f439851db43d0ba5997337df154668eb");
}

TEST_CASE("hmac-sha256: RFC 4231 test cases 1, 2, 3, 6") {
  CHECK(Mac(std::string(20, '\x0b'), "Hi There") ==
        "b0344c61d8db38535ca8afceaf0bf12b881dc200c9833da726e9376c2e32cff7");
  CHECK(Mac("Jefe", "what do ya want for nothing?") ==
        "5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843");
  CHECK(Mac(std::string(20, '\xaa'), std::string(50, '\xdd')) ==
        "773ea91e36800e46854db8ebd09181a72959098b3ef8c122d9635514ced565fe");
  CHECK(Mac(std::string(131, '\xaa'), "Test Using Larger Than Block-Size Key - Hash Key First") ==
        "60e431591ee0b67f0d8a26aacbf5b77f8e0bc6213728c5140546040f0ee37f54");
}

TEST_CASE("hex: both cases read; wrong lengths and other characters do not") {
  unsigned char b[4] = {0, 0, 0, 0};
  REQUIRE(FromHex("00ffA1b2", b, 4));
  CHECK(b[0] == 0x00);
  CHECK(b[1] == 0xff);
  CHECK(b[2] == 0xa1);
  CHECK(b[3] == 0xb2);
  CHECK(ToHex(b, 4) == "00ffa1b2");
  CHECK_FALSE(FromHex("00ffa1", b, 4));
  CHECK_FALSE(FromHex("00ffa1b2c3", b, 4));
  CHECK_FALSE(FromHex("00ffa1bg", b, 4));
  CHECK_FALSE(FromHex("00ff a1b", b, 4));
  CHECK(ToHex(b, 0).empty());
}
