// Icon file writer and the committed app icon.
#include "app/ico.h"
#include "core/util/files.h"
#include "third_party/doctest/doctest.h"

using namespace lhsync;

TEST_CASE("icon file of DIB and PNG entries") {
  IcoImage small;
  small.size = 16;
  small.bgra.assign(16 * 16 * 4, 0);
  small.bgra[0] = 1;  // top-left pixel blue 1
  IcoImage big;
  big.size = 256;
  big.png = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A, 0, 0, 0, 0};
  std::vector<uint8_t> ico = BuildIco({small, big});
  std::vector<IcoEntry> e;
  REQUIRE(ReadIcoDirectory(ico, e));
  REQUIRE(e.size() == 2);
  CHECK(e[0].width == 16);
  CHECK(e[0].height == 16);
  CHECK(e[0].bits == 32);
  CHECK_FALSE(e[0].png);
  CHECK(e[0].size == 40 + 16 * 16 * 4 + 4 * 16);
  CHECK(e[1].width == 256);
  CHECK(e[1].png);
  CHECK(e[1].size == 12);
  // DIB rows are bottom-up: the top-left pixel is in the last row.
  size_t px = e[0].offset + 40 + 15 * 16 * 4;
  CHECK(ico[px] == 1);
  CHECK_FALSE(ReadIcoDirectory({0, 0, 2, 0, 0, 0}, e));
}

TEST_CASE("unpremultiply") {
  std::vector<uint8_t> p = {64, 32, 0, 128, 5, 5, 5, 0, 9, 9, 9, 255};
  UnpremultiplyBgra(p);
  CHECK(p[0] == 128);
  CHECK(p[1] == 64);
  CHECK(p[4] == 5);
  CHECK(p[8] == 9);
}

TEST_CASE("app/res/LHSync.ico holds every size") {
  std::string text;
  REQUIRE(ReadFile("app/res/LHSync.ico", text));
  std::vector<uint8_t> bytes(text.begin(), text.end());
  std::vector<IcoEntry> e;
  REQUIRE(ReadIcoDirectory(bytes, e));
  REQUIRE(e.size() == sizeof(kIcoSizes) / sizeof(kIcoSizes[0]));
  for (size_t i = 0; i < e.size(); i++) {
    CHECK(e[i].width == kIcoSizes[i]);
    CHECK(e[i].height == kIcoSizes[i]);
    CHECK(e[i].bits == 32);
    CHECK(e[i].png == (kIcoSizes[i] == 256));
  }
}
