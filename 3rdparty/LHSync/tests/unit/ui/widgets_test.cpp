// Toolkit pieces: SVG path parsing, colours, text wrapping, scroll math, widget hits and hover.
#include "ui/theme.h"
#include "ui/widgets.h"
#include "ui_test_util.h"

using namespace uitest;

TEST_CASE("svg path: absolute and relative commands, offset") {
  Path p = ParseSvgPath("M91.5,299 q4.5,-6.5 9,0", 0, 0);
  REQUIRE(p.segs.size() == 2);
  CHECK(p.segs[1].kind == PathSeg::Quad);
  CHECK(Near(p.segs[1].x1, 96));
  CHECK(Near(p.segs[1].y1, 292.5f));
  CHECK(Near(p.segs[1].x, 100.5f));
  p = ParseSvgPath("M-7.5,-11.5 h10 l6.5,6.5 v16.5 h-16.5 z M0,0 L1,1", 100, 200);
  REQUIRE(p.segs.size() == 8);
  CHECK(Near(p.segs[0].x, 92.5f));
  CHECK(Near(p.segs[3].y, 211.5f));
  CHECK(p.segs[5].kind == PathSeg::Close);
  p = ParseSvgPath("M57,484 H1223 V574 a5.5,5.5 0 0 1 -5.5,5.5 Z");
  REQUIRE(p.segs.size() == 5);
  CHECK(p.segs[3].kind == PathSeg::Arc);
  CHECK(p.segs[3].sweep);
  CHECK_FALSE(p.segs[3].large);
  CHECK(Near(p.segs[3].x, 1217.5f));
  CHECK(Near(p.segs[3].y, 579.5f));
  p = ParseSvgPath("M1,1 L2,2 X3,3");
  CHECK(p.segs.size() == 2);
}

TEST_CASE("colours and text") {
  CHECK(Lighten(Rgb(0x373737), 0.08f) == Rgb(0x474747));
  CHECK(Lighten(Rgb(0x000000), 1.0f) == Rgb(0xFFFFFF));
  RecordingCanvas rc = Rec();
  auto lines = WrapText(rc, "aa bb cc dd", Type::Body, 55);  // 10 per byte
  REQUIRE(lines.size() == 2);
  CHECK(lines[0] == "aa bb");
  CHECK(lines[1] == "cc dd");
  CHECK(ButtonWidth(rc, "Install") == 100);
  CHECK(ButtonWidth(rc, "Save report") == 133);
}

TEST_CASE("scroll view") {
  ScrollView s;
  s.viewport = Rect{0, 140, 1280, 360};
  s.content_bottom = 736;
  CHECK(s.Max() == 260);
  s.Wheel(-1, 96);
  CHECK(s.offset == 96);
  s.Wheel(-5, 96);
  CHECK(s.offset == 260);
  s.Wheel(9, 96);
  CHECK(s.offset == 0);
  s.content_bottom = 100;
  CHECK(s.Max() == 0);
}

TEST_CASE("widgets: hits, hover, disabled") {
  RecordingCanvas rc = Rec();
  Button b(Rect{100, 100, 120, 44}, "Save report", Button::OnCard, "cmd:save_report");
  CHECK(b.HitAction(110, 110) == "cmd:save_report");
  CHECK(b.HitAction(99, 110).empty());
  CHECK(b.HitAction(110, 144).empty());
  DrawState st;
  st.hover_x = 150;
  st.hover_y = 120;
  b.Draw(rc, st);
  CHECK(rc.All(DrawOp::FillRect)[0]->color == Lighten(theme::kButtonOnCard, 0.08f));
  b.enabled = false;
  CHECK(b.HitAction(110, 110).empty());

  ToggleSwitch t(rc, 1200, 192, true, "On", "Off", "cmd:x");
  CHECK(Same(t.box, Rect{1146, 178, 54, 28}));
  CHECK(t.Hit(1150, 190));
  CHECK(t.Hit(1110, 190));  // label
  CHECK_FALSE(t.Hit(1000, 190));

  const float xs[] = {56, 150, 252, 366};
  Tabs tabs(rc, {"Status", "Details", "Settings", "Modules"}, xs, 122, 0, "tab");
  CHECK(tabs.HitAction(60, 120) == "tab:0");
  CHECK(tabs.HitAction(400, 120) == "tab:3");
  CHECK(tabs.HitAction(130, 120).empty());
  CHECK(tabs.HitAction(60, 150).empty());

  Expander e(Rect{56, 412, 1168, 72}, "Base stations", 2, true);
  e.action = "expand:stations";
  CHECK(e.TotalHeight() == 168);
  CHECK(e.RowTop(1) == 532);
  CHECK(e.HitAction(600, 448) == "expand:stations");
  CHECK(e.HitAction(600, 500).empty());
  e.open = false;
  CHECK(e.TotalHeight() == 72);

  Scene sc;
  sc.scroll.viewport = Rect{0, 140, 1280, 660};
  sc.Add<Button>(Scene::Content, Rect{0, 100, 100, 44}, "A", Button::OnPage, "a");  // above the viewport
  sc.Add<Button>(Scene::Content, Rect{0, 200, 100, 44}, "B", Button::OnPage, "b");
  CHECK(sc.HitAction(10, 120).empty());
  CHECK(sc.HitAction(10, 210) == "b");
  CHECK_FALSE(sc.Animated());
  sc.Add<StateIcon>(Scene::Content, StateIcon::Progress, 84.0f, 192.0f, true);
  CHECK(sc.Animated());
}

TEST_CASE("text box: the caret stays in the box when the text is longer") {
  RecordingCanvas rc = Rec();
  Rect box{100, 10, 200, 44};
  const std::string text(60, 'x');  // 600 wide
  for (size_t caret : {(size_t)0, text.size() / 2, text.size()}) {
    rc.Reset();
    TextBox t(box, "a", text, "", caret, "focus:a");
    DrawState st;
    st.focus = "a";
    t.Draw(rc, st);
    const DrawOp *line = nullptr;
    for (auto &op : rc.ops())
      if (op.kind == DrawOp::Line && op.width == 1.5f) line = &op;
    REQUIRE(line);
    CHECK(line->x >= box.x);
    CHECK(line->x <= box.Right() - 2);
    const DrawOp *shown = rc.FindText(text);
    REQUIRE(shown);
    CHECK(line->x == doctest::Approx(shown->x + 10.0f * (float)caret));
  }
}
