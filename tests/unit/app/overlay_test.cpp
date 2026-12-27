// Pure parts of the dashboard overlay.
#include <string>

#include "app/overlay.h"
#include "third_party/doctest/doctest.h"

using namespace lhsync::overlay;

TEST_CASE("overlay identity and texture") {
  CHECK(std::string(kKey) == "lhsync.dashboard");
  CHECK(std::string(kName) == "LHSync");
  TextureSize t = PageTextureSize();
  CHECK(t.width == 1280);
  CHECK(t.height == 800);
  CHECK(kThumbSize == 256);
}

TEST_CASE("mouse events: texture pixels with y from the bottom become page units from the top") {
  Input in = MapEvent(kEvMouseMove, 100, 700, 0, 800);
  CHECK(in.kind == InputKind::Move);
  CHECK(in.x == 100);
  CHECK(in.y == 100);
  in = MapEvent(kEvMouseButtonDown, 1280, 0, 0, 800);
  CHECK(in.kind == InputKind::Down);
  CHECK(in.y == 800);
  in = MapEvent(kEvMouseButtonUp, 640, 400, 0, 800);
  CHECK(in.kind == InputKind::Up);
  CHECK(in.x == 640);
  CHECK(in.y == 400);
}

TEST_CASE("scroll, focus, visibility and quit events") {
  Input in = MapEvent(kEvScrollDiscrete, 0, 0, -1, 800);
  CHECK(in.kind == InputKind::Scroll);
  CHECK(in.notches == -1);
  in = MapEvent(kEvScrollSmooth, 0, 0, 0.25f, 800);
  CHECK(in.kind == InputKind::Scroll);
  CHECK(in.notches == 0.25f);
  CHECK(MapEvent(kEvFocusLeave, 0, 0, 0, 800).kind == InputKind::Leave);
  CHECK(MapEvent(kEvOverlayShown, 0, 0, 0, 800).kind == InputKind::Shown);
  CHECK(MapEvent(kEvOverlayHidden, 0, 0, 0, 800).kind == InputKind::Hidden);
  CHECK(MapEvent(kEvQuit, 0, 0, 0, 800).kind == InputKind::Quit);
  CHECK(MapEvent(12345, 1, 2, 3, 800).kind == InputKind::None);
}

TEST_CASE("drawing schedule") {
  CHECK_FALSE(DrawDue(10.0, 0.0, false, true));  // hidden
  CHECK(DrawDue(10.0, 0.0, true, false));
  CHECK_FALSE(DrawDue(10.1, 10.0, true, false));  // 0.1 s < 0.25 s
  CHECK(DrawDue(10.25, 10.0, true, false));
  CHECK_FALSE(DrawDue(10.02, 10.0, true, true));  // 20 ms < 33 ms
  CHECK(DrawDue(10.034, 10.0, true, true));
  CHECK(InitDue(5.0, 0.0));
  CHECK_FALSE(InitDue(4.9, 0.0));
  CHECK(InitDue(0.0, -1e9));
}

TEST_CASE("premultiplied BGRA to straight RGBA") {
  std::vector<uint8_t> bgra = {10, 20, 30, 255, 0, 0, 0, 0, 64, 32, 16, 128};
  std::vector<uint8_t> rgba;
  BgraToRgba(bgra, rgba);
  REQUIRE(rgba.size() == 12);
  CHECK(rgba[0] == 30);
  CHECK(rgba[1] == 20);
  CHECK(rgba[2] == 10);
  CHECK(rgba[3] == 255);
  CHECK(rgba[7] == 0);
  CHECK(rgba[8] == 32);   // 16 * 255 / 128
  CHECK(rgba[9] == 64);   // 32 * 255 / 128
  CHECK(rgba[10] == 128); // 64 * 255 / 128 rounds to 128
  CHECK(rgba[11] == 128);
}
