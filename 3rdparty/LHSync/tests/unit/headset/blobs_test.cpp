// headsets/common/blobs.h on synthetic images.
#include <vector>

#include "headsets/common/blobs.h"
#include "third_party/doctest/doctest.h"

namespace {

struct Image {
  int w, h;
  std::vector<unsigned char> px;
  std::vector<unsigned short> cells;
  std::vector<int> lab;
  std::vector<unsigned char> hot;
  bl_bufs b{};

  Image(int w_, int h_, unsigned char fill = 10, int hot_cap = -1)
      : w(w_), h(h_), px((size_t)w_ * h_ + 8, fill), cells((size_t)(w_ / 16) * (h_ / 16) + 1),
        lab((size_t)(w_ / 16) * (h_ / 16) + 1) {
    int nc = (w / 16) * (h / 16);
    int cap = hot_cap < 0 ? nc : hot_cap;
    hot.assign((size_t)cap + 1, 0);
    b.scratch = px.data();
    b.cells = cells.data();
    b.lab = lab.data();
    b.hot = hot.data();
    b.hot_cap = cap;
  }
  void Square(int x0, int y0, int size, unsigned char v) {
    for (int y = y0; y < y0 + size; y++)
      for (int x = x0; x < x0 + size; x++)
        if (x >= 0 && x < w && y >= 0 && y < h) px[(size_t)y * w + x] = v;
  }
  int Scan(bl_out &o, int mean10 = 100) { return bl_scan(&b, w, h, mean10, 64, &o); }
};

}  // namespace

TEST_CASE("blobs: one dot") {
  Image im(640, 480);
  im.Square(99, 199, 3, 255);
  bl_out o;
  REQUIRE(im.Scan(o) == 1);
  CHECK(o.np[0] == 9);
  CHECK(o.pk[0] == 255);
  CHECK(o.sx[0] / o.np[0] == 1005);  // x 99..101: centre 100.5 px
  CHECK(o.sy[0] / o.np[0] == 2005);
}

TEST_CASE("blobs: two dots") {
  Image im(640, 480);
  im.Square(40, 40, 4, 255);
  im.Square(500, 300, 2, 252);
  bl_out o;
  REQUIRE(im.Scan(o) == 2);
  CHECK(o.np[0] == 16);
  CHECK(o.sx[0] / o.np[0] == 420);
  CHECK(o.np[1] == 4);
  CHECK(o.pk[1] == 252);
  CHECK(o.sx[1] / o.np[1] == 5010);
}

TEST_CASE("blobs: dots in neighbouring cells form one blob") {
  Image im(640, 480);
  im.Square(30, 30, 4, 255);  // cells (1,1) and (2,2): 8-connected
  bl_out o;
  REQUIRE(im.Scan(o) == 1);
  CHECK(o.np[0] == 16);
}

TEST_CASE("blobs: a blob over the size limit is reported with its pixel count") {
  Image im(640, 480);
  im.Square(200, 100, 30, 255);  // 900 px > 400 px (blob_px_max of the PC side)
  bl_out o;
  REQUIRE(im.Scan(o) == 1);
  CHECK(o.np[0] == 900);
  CHECK(o.sx[0] / o.np[0] == 2150);
}

TEST_CASE("blobs: at most BL_MAXB blobs") {
  Image im(640, 480);
  for (int i = 0; i < 60; i++) im.Square(8 + (i % 10) * 64, 8 + (i / 10) * 64, 2, 255);
  bl_out o;
  CHECK(im.Scan(o) == BL_MAXB);
}

TEST_CASE("blobs: image edges") {
  SUBCASE("corners") {
    Image im(640, 480);
    im.Square(0, 0, 2, 255);
    im.Square(638, 478, 2, 255);
    bl_out o;
    REQUIRE(im.Scan(o) == 2);
    CHECK(o.sx[0] / o.np[0] == 10);
    CHECK(o.sx[1] / o.np[1] == 6390);
    CHECK(o.sy[1] / o.np[1] == 4790);
  }
  SUBCASE("the strip right of the last full cell is not scanned") {
    Image im(650, 490);
    im.Square(642, 100, 3, 255);
    im.Square(100, 482, 3, 255);
    bl_out o;
    CHECK(im.Scan(o) == 0);
  }
  SUBCASE("a dot at the last full cell") {
    Image im(650, 490);
    im.Square(636, 476, 3, 255);  // x 636..638 < 640, y 476..478 < 480
    bl_out o;
    REQUIRE(im.Scan(o) == 1);
    CHECK(o.np[0] == 9);
  }
}

TEST_CASE("blobs: dim pass") {
  SUBCASE("a dot under the saturation threshold") {
    Image im(640, 480);
    im.Square(300, 200, 3, 150);
    bl_out o;
    REQUIRE(im.Scan(o, 100) == 1);  // T = max(4 x 10, 64) = 64
    CHECK(o.np[0] == 9);
    CHECK(o.pk[0] == 150);
  }
  SUBCASE("the glow of a saturated dot is left out") {
    Image im(640, 480);
    im.Square(296, 196, 11, 120);  // glow
    im.Square(300, 200, 3, 255);   // core
    bl_out o;
    REQUIRE(im.Scan(o, 100) == 1);
    CHECK(o.np[0] == 9);
  }
  SUBCASE("a bright frame raises the threshold") {
    Image im(640, 480, 60);
    im.Square(300, 200, 3, 245);
    bl_out o;
    CHECK(im.Scan(o, 600) == 1);   // T = 240
    CHECK(im.Scan(o, 4000) == 0);  // T = 1600: no dim pass
  }
  SUBCASE("no dim pass when the hot map holds fewer cells than the image") {
    Image im(640, 480, 10, 100);
    im.Square(300, 200, 3, 150);
    im.Square(100, 100, 2, 255);
    bl_out o;
    REQUIRE(im.Scan(o, 100) == 1);
    CHECK(o.np[0] == 4);
  }
}
