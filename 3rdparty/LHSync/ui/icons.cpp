#include "ui/icons.h"

namespace lhsync {
namespace ui {

namespace {

void StrokeRoundRect(Canvas &cv, float cx, float cy, float x, float y, float w, float h, float r, Color c, float lw) {
  cv.StrokeRect(Rect{cx + x, cy + y, w, h}, r, c, lw);
}

void StrokeSvg(Canvas &cv, const char *d, float cx, float cy, Color c, float lw) {
  cv.StrokePath(ParseSvgPath(d, cx, cy), c, lw);
}

}  // namespace

float IconStrokeWidth(Icon icon) {
  switch (icon) {
    case Icon::CheckLarge:
    case Icon::Exclamation:
    case Icon::Cross:
      return 4;
    case Icon::CheckSmall:
    case Icon::ExclamationSmall:
    case Icon::CrossSmall:
    case Icon::Info:
      return 2.2f;
    default:
      return 1.7f;
  }
}

void DrawIcon(Canvas &cv, Icon icon, float cx, float cy, Color c) {
  float lw = IconStrokeWidth(icon);
  switch (icon) {
    case Icon::Headset:
      StrokeRoundRect(cv, cx, cy, -13, -8, 26, 15, 4.5f, c, lw);
      StrokeSvg(cv, "M-4.5,7 q4.5,-6.5 9,0", cx, cy, c, lw);
      break;
    case Icon::Camera:
      StrokeRoundRect(cv, cx, cy, -13, -8, 26, 17, 3.5f, c, lw);
      cv.StrokeCircle(cx, cy + 0.5f, 4.5f, c, lw);
      StrokeSvg(cv, "M-5.5,-8 l2,-3.5 h7 l2,3.5", cx, cy, c, lw);
      break;
    case Icon::BaseStation:
      StrokeRoundRect(cv, cx, cy, -11, -11, 22, 22, 5, c, lw);
      cv.StrokeCircle(cx, cy, 4.5f, c, lw);
      break;
    case Icon::Alignment:
      cv.StrokeCircle(cx, cy, 9.5f, c, lw);
      StrokeSvg(cv, "M0,-13.5 v7 M0,6.5 v7 M-13.5,0 h7 M6.5,0 h7", cx, cy, c, lw);
      break;
    case Icon::Report:
      StrokeSvg(cv, "M-7.5,-11.5 h10 l6.5,6.5 v16.5 h-16.5 z", cx, cy, c, lw);
      StrokeSvg(cv, "M2.5,-11.5 v6.5 h6.5 M-4,1 h9 M-4,6 h9", cx, cy, c, lw);
      break;
    case Icon::ChevronUp:
      StrokeSvg(cv, "M-7,3.5 l7,-7 l7,7", cx, cy, c, lw);
      break;
    case Icon::ChevronDown:
      StrokeSvg(cv, "M-7,-3.5 l7,7 l7,-7", cx, cy, c, lw);
      break;
    case Icon::CheckLarge:
      StrokeSvg(cv, "M-12,1 l8.5,8.5 l16,-17.5", cx, cy, c, lw);
      break;
    case Icon::CheckSmall:
      StrokeSvg(cv, "M-5.5,0.5 l3.9,3.9 l7.4,-8.1", cx, cy, c, lw);
      break;
    case Icon::Exclamation:
      cv.Line(cx, cy - 12, cx, cy + 3, c, lw);
      cv.FillCircle(cx, cy + 11, 2.6f, c);
      break;
    case Icon::ExclamationSmall:
      cv.Line(cx, cy - 5.5f, cx, cy + 1.5f, c, lw);
      cv.FillCircle(cx, cy + 5.2f, 1.4f, c);
      break;
    case Icon::Cross:
      cv.Line(cx - 8.5f, cy - 8.5f, cx + 8.5f, cy + 8.5f, c, lw);
      cv.Line(cx + 8.5f, cy - 8.5f, cx - 8.5f, cy + 8.5f, c, lw);
      break;
    case Icon::CrossSmall:
      cv.Line(cx - 4, cy - 4, cx + 4, cy + 4, c, lw);
      cv.Line(cx + 4, cy - 4, cx - 4, cy + 4, c, lw);
      break;
    case Icon::Pause:
      cv.FillRect(Rect{cx - 8.5f, cy - 10, 5.5f, 20}, 1.5f, c);
      cv.FillRect(Rect{cx + 3, cy - 10, 5.5f, 20}, 1.5f, c);
      break;
    case Icon::Info:
      cv.Line(cx, cy - 1.5f, cx, cy + 5.5f, c, lw);
      cv.FillCircle(cx, cy - 5.2f, 1.4f, c);
      break;
  }
}

void DrawAppIcon(Canvas &cv, float x, float y, float size) {
  // Geometry on a 256-unit grid.
  const Color bg = Rgb(0x14161B), plate = Rgb(0x252932), body = Rgb(0xECEEF2), blue = Rgb(0x5B8CFF),
              green = Rgb(0x3CCF6E);
  float k = size / 256.0f;
  auto R = [&](float rx, float ry, float rw, float rh) { return Rect{x + rx * k, y + ry * k, rw * k, rh * k}; };
  cv.FillRect(R(0, 0, 256, 256), 0, bg);
  cv.FillRect(R(16, 16, 224, 224), 48 * k, plate);
  cv.FillRect(R(54, 66, 70, 70), 18 * k, body);  // base station
  cv.FillCircle(x + 89 * k, y + 101 * k, 20 * k, bg);
  cv.FillCircle(x + 89 * k, y + 101 * k, 10 * k, blue);
  for (int i = 0; i < 3; i++)  // laser fan
    cv.Line(x + 118 * k, y + (112 + i * 14) * k, x + 170 * k, y + (140 + i * 18) * k, blue, 8 * k);
  cv.FillRect(R(140, 150, 86, 52), 20 * k, green);  // headset visor
  cv.FillCircle(x + 166 * k, y + 176 * k, 9 * k, bg);
  cv.FillCircle(x + 200 * k, y + 176 * k, 9 * k, bg);
}

}  // namespace ui
}  // namespace lhsync
