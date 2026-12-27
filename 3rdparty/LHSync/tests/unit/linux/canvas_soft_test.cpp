// Software canvas: primitives against pixel probes, text measuring, ellipsis, a missing font.
#include <cstdio>
#include <memory>
#include <string>

#include "third_party/doctest/doctest.h"
#include "ui/canvas_soft.h"
#include "ui/offscreen.h"

using namespace lhsync::ui;

namespace {

struct Px {
  int r, g, b, a;
};

Px At(const SoftTarget &t, int x, int y) {
  const uint8_t *p = t.Data() + ((size_t)y * t.Width() + x) * 4;
  return Px{p[2], p[1], p[0], p[3]};
}

bool Is(Px p, Color c, int tol = 2) {
  auto near = [tol](int a, int b) { return a - b <= tol && b - a <= tol; };
  return near(p.r, c.r) && near(p.g, c.g) && near(p.b, c.b) && near(p.a, c.a);
}

const Color kBg = Rgb(0x202020);
const Color kInk = Rgb(0x60CDFF);

std::unique_ptr<SoftTarget> Target(int w = 100, int h = 100) {
  std::unique_ptr<SoftTarget> t = CreateSoftTarget(w, h);
  REQUIRE(t);
  return t;
}

}  // namespace

TEST_CASE("canvas_soft: filled rectangle inside and outside") {
  auto t = Target();
  Canvas &cv = t->Begin(1.0f);
  cv.Clear(kBg);
  cv.FillRect(Rect{10, 20, 30, 40}, 0, kInk);
  t->End();
  CHECK(Is(At(*t, 11, 21), kInk));
  CHECK(Is(At(*t, 38, 58), kInk));
  CHECK(Is(At(*t, 25, 40), kInk));
  CHECK(Is(At(*t, 8, 40), kBg));
  CHECK(Is(At(*t, 41, 40), kBg));
  CHECK(Is(At(*t, 25, 18), kBg));
  CHECK(Is(At(*t, 25, 61), kBg));
  CHECK(Is(At(*t, 99, 99), kBg));
}

TEST_CASE("canvas_soft: the scale maps page units to pixels") {
  auto t = Target();
  Canvas &cv = t->Begin(2.0f);
  CHECK(cv.Scale() == 2.0f);
  cv.Clear(kBg);
  cv.FillRect(Rect{10, 10, 10, 10}, 0, kInk);  // pixels 20..40
  t->End();
  CHECK(Is(At(*t, 21, 21), kInk));
  CHECK(Is(At(*t, 38, 38), kInk));
  CHECK(Is(At(*t, 18, 30), kBg));
  CHECK(Is(At(*t, 42, 30), kBg));
}

TEST_CASE("canvas_soft: a rounded corner leaves its corner pixel empty") {
  auto t = Target();
  Canvas &cv = t->Begin(1.0f);
  cv.Clear(kBg);
  cv.FillRect(Rect{10, 10, 60, 60}, 20, kInk);
  t->End();
  CHECK(Is(At(*t, 11, 11), kBg));    // outside the arc of radius 20
  CHECK(Is(At(*t, 68, 68), kBg));
  CHECK(Is(At(*t, 15, 40), kInk));   // edge midpoint
  CHECK(Is(At(*t, 40, 11), kInk));
  CHECK(Is(At(*t, 18, 18), kInk));   // inside the arc: 10 - 8 * sqrt(2) < 20 - 8.5
}

TEST_CASE("canvas_soft: stroked rectangle, circle, arc, line and path") {
  auto t = Target();
  Canvas *cv = &t->Begin(1.0f);
  cv->Clear(kBg);
  cv->StrokeRect(Rect{10.5f, 10.5f, 30, 30}, 0, kInk, 1);
  t->End();
  CHECK(Is(At(*t, 10, 25), kInk));
  CHECK(Is(At(*t, 25, 25), kBg));

  cv = &t->Begin(1.0f);
  cv->Clear(kBg);
  cv->FillCircle(50, 50, 10, kInk);
  t->End();
  CHECK(Is(At(*t, 50, 50), kInk));
  CHECK(Is(At(*t, 50, 62), kBg));

  cv = &t->Begin(1.0f);
  cv->Clear(kBg);
  cv->StrokeCircle(50, 50, 20, kInk, 4);
  t->End();
  CHECK(Is(At(*t, 50, 50), kBg));
  CHECK(Is(At(*t, 70, 50), kInk));

  // Arc from 0 to 90 degrees runs clockwise on the page: from (cx + r, cy) to (cx, cy + r).
  cv = &t->Begin(1.0f);
  cv->Clear(kBg);
  cv->StrokeArc(50, 50, 20, 0, 90, kInk, 4);
  t->End();
  CHECK(Is(At(*t, 64, 64), kInk));  // 45 degrees, below right
  CHECK(Is(At(*t, 36, 36), kBg));   // 225 degrees
  CHECK(Is(At(*t, 64, 36), kBg));   // 315 degrees

  cv = &t->Begin(1.0f);
  cv->Clear(kBg);
  cv->Line(10, 80, 90, 80, kInk, 4);
  t->End();
  CHECK(Is(At(*t, 50, 80), kInk));
  CHECK(Is(At(*t, 50, 75), kBg));

  Path p;
  p.MoveTo(20, 20).LineTo(80, 20).LineTo(50, 80).Close();
  cv = &t->Begin(1.0f);
  cv->Clear(kBg);
  cv->FillPath(p, kInk);
  t->End();
  CHECK(Is(At(*t, 50, 40), kInk));
  CHECK(Is(At(*t, 25, 70), kBg));
}

TEST_CASE("canvas_soft: clips nest and drop drawing outside the innermost one") {
  auto t = Target();
  Canvas &cv = t->Begin(1.0f);
  cv.Clear(kBg);
  cv.PushClip(Rect{10, 10, 60, 60});
  cv.PushClip(Rect{30, 30, 60, 60});
  cv.FillRect(Rect{0, 0, 100, 100}, 0, kInk);
  cv.PopClip();
  cv.FillRect(Rect{0, 0, 20, 20}, 0, Rgb(0xFF0000));
  cv.PopClip();
  t->End();
  CHECK(Is(At(*t, 31, 31), kInk));
  CHECK(Is(At(*t, 69, 69), kInk));
  CHECK(Is(At(*t, 71, 50), kBg));   // outside the outer clip
  CHECK(Is(At(*t, 20, 50), kBg));   // outside the inner clip
  CHECK(Is(At(*t, 15, 15), Rgb(0xFF0000)));
  CHECK(Is(At(*t, 5, 5), kBg));
}

TEST_CASE("canvas_soft: offscreen target pixels and PNG") {
  std::unique_ptr<OffscreenTarget> o = CreateOffscreenTarget(40, 30, 1.0f);
  REQUIRE(o);
  Canvas &cv = o->Begin();
  cv.Clear(kBg);
  CHECK(o->End());
  std::vector<uint8_t> px;
  REQUIRE(o->Pixels(px));
  REQUIRE(px.size() == 40u * 30u * 4u);
  CHECK(px[0] == 0x20);
  CHECK(px[3] == 0xFF);
  std::string path = "canvas_soft_test.png";
  REQUIRE(o->SavePng(path));
  FILE *f = std::fopen(path.c_str(), "rb");
  REQUIRE(f);
  unsigned char sig[8] = {0};
  CHECK(std::fread(sig, 1, 8, f) == 8);
  std::fclose(f);
  std::remove(path.c_str());
  CHECK(sig[1] == 'P');
  CHECK(sig[2] == 'N');
  CHECK(sig[3] == 'G');
}

TEST_CASE("canvas_soft: text measuring") {
  std::shared_ptr<SoftFonts> fonts = DefaultFonts();
  if (!fonts->ok()) {
    MESSAGE("no system font: " << fonts->error() << "; text measuring of the default faces skipped");
    return;
  }
  MESSAGE("face: " << fonts->files().family);
  Canvas &m = MeasureCanvas();
  std::string s = "Base stations 2 of 2 seen";
  float prev = 0;
  for (size_t n = 1; n <= s.size(); n++) {
    float w = m.MeasureText(s.substr(0, n), Type::Body);
    CHECK(w >= prev);
    prev = w;
  }
  CHECK(m.MeasureText(s, Type::Body) == m.MeasureText(std::string(s), Type::Body));
  CHECK(m.MeasureText("", Type::Body) == 0);
  CHECK(m.MeasureText("LHSync", Type::Title) > m.MeasureText("LHSync", Type::Body));
  // A body line of 20 units: 30 characters measure between 150 and 450 units.
  float w = m.MeasureText("abcdefghijklmnopqrstuvwxyzabcd", Type::Body);
  CHECK(w > 150);
  CHECK(w < 450);
}

TEST_CASE("canvas_soft: text is drawn left of, around or right of its anchor") {
  std::shared_ptr<SoftFonts> fonts = DefaultFonts();
  if (!fonts->ok()) {
    MESSAGE("no system font; text drawing skipped");
    return;
  }
  auto t = Target(200, 60);
  auto ink_columns = [&](float x, Align a, int &lo, int &hi) {
    Canvas &cv = t->Begin(1.0f);
    cv.Clear(kBg);
    cv.Text(x, 40, "HHHH", Type::Body, Rgb(0xFFFFFF), a);
    t->End();
    lo = 1000;
    hi = -1;
    for (int y = 0; y < 60; y++)
      for (int c = 0; c < 200; c++)
        if (At(*t, c, y).r > 128) {
          if (c < lo) lo = c;
          if (c > hi) hi = c;
        }
  };
  int lo, hi;
  ink_columns(100, Align::Left, lo, hi);
  CHECK(lo >= 99);
  ink_columns(100, Align::Right, lo, hi);
  CHECK(hi <= 101);
  ink_columns(100, Align::Center, lo, hi);
  CHECK(lo < 100);
  CHECK(hi > 100);
  // Baseline 40: the capitals end on it and reach above it.
  Canvas &cv = t->Begin(1.0f);
  cv.Clear(kBg);
  cv.Text(10, 40, "HHHH", Type::Body, Rgb(0xFFFFFF), Align::Left);
  t->End();
  bool below = false, above = false;
  for (int c = 0; c < 200; c++) {
    if (At(*t, c, 43).r > 128) below = true;
    if (At(*t, c, 30).r > 128) above = true;
  }
  CHECK_FALSE(below);
  CHECK(above);
}

TEST_CASE("canvas_soft: a missing font gives an error text and no crash") {
  FontFiles f = FindFontFiles({"/nonexistent-lhsync-font-dir"});
  CHECK(f.family.empty());
  CHECK_FALSE(f.error.empty());
  auto fonts = std::make_shared<SoftFonts>(f);
  CHECK_FALSE(fonts->ok());
  CHECK_FALSE(fonts->error().empty());
  CHECK(fonts->Measure("abc", Type::Body) == doctest::Approx(30.0));
  std::unique_ptr<SoftTarget> t = CreateSoftTarget(50, 50, fonts);
  REQUIRE(t);
  Canvas &cv = t->Begin(1.0f);
  cv.Clear(kBg);
  cv.Text(5, 30, "text", Type::Body, Rgb(0xFFFFFF), Align::Left);
  CHECK(cv.MeasureText("abcd", Type::Caption) == doctest::Approx(34.0));
  t->End();
  CHECK(Is(At(*t, 10, 25), kBg));

  FontFiles unreadable;
  unreadable.family = "Liberation Sans";
  unreadable.regular = unreadable.semibold = "/nonexistent-lhsync-font-dir/LiberationSans-Regular.ttf";
  SoftFonts bad(unreadable);
  CHECK_FALSE(bad.ok());
  CHECK(bad.error().find("unreadable") != std::string::npos);
}

TEST_CASE("canvas_soft: font folders start with LHSYNC_FONT_DIR") {
  std::vector<std::string> dirs = FontDirs();
  REQUIRE(!dirs.empty());
  const char *env = std::getenv("LHSYNC_FONT_DIR");
  if (env && *env) CHECK(dirs[0] == env);
  bool host = false;
  for (const std::string &d : dirs)
    if (d == "/run/host/fonts") host = true;
  CHECK(host);
}
