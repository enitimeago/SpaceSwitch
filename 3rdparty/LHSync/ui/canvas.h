// Drawing interface in page units.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace lhsync {
namespace ui {

struct Color {
  uint8_t r = 0, g = 0, b = 0, a = 255;
  bool operator==(const Color &o) const { return r == o.r && g == o.g && b == o.b && a == o.a; }
  bool operator!=(const Color &o) const { return !(*this == o); }
};

// 0xRRGGBB.
constexpr Color Rgb(uint32_t hex, uint8_t a = 255) {
  return Color{(uint8_t)(hex >> 16), (uint8_t)(hex >> 8), (uint8_t)hex, a};
}

// c mixed with white: f = 0 gives c, f = 1 gives white.
Color Lighten(Color c, float f);

struct Rect {
  float x = 0, y = 0, w = 0, h = 0;
  float Right() const { return x + w; }
  float Bottom() const { return y + h; }
  bool Contains(float px, float py) const { return px >= x && px < x + w && py >= y && py < y + h; }
  // The rectangle moved inwards by d on every side.
  Rect Inset(float d) const { return Rect{x + d, y + d, w - 2 * d, h - 2 * d}; }
  bool operator==(const Rect &o) const { return x == o.x && y == o.y && w == o.w && h == o.h; }
};

enum class Align { Left, Center, Right };

// Type ramp of the page (sizes in page units).
enum class Type {
  Caption,     // 17, regular
  Body,        // 20, regular
  StateTitle,  // 28, semibold, display face
  Title,       // 40, semibold, display face
};

float TypeSize(Type t);
int TypeWeight(Type t);       // 400 regular, 600 semibold
bool TypeDisplayFace(Type t);  // true: the display face of the family (sizes 28 and 40)

// A vector path in absolute page coordinates. Arcs keep their SVG parameters.
struct PathSeg {
  enum Kind { Move, Line, Quad, Cubic, Arc, Close } kind = Move;
  float x = 0, y = 0;            // end point
  float x1 = 0, y1 = 0;          // Quad, Cubic: first control point
  float x2 = 0, y2 = 0;          // Cubic: second control point
  float rx = 0, ry = 0, rot = 0;  // Arc: radii and x-axis rotation (degrees)
  bool large = false, sweep = false;  // Arc: SVG flags
};

struct Path {
  std::vector<PathSeg> segs;
  Path &MoveTo(float x, float y);
  Path &LineTo(float x, float y);
  Path &QuadTo(float cx, float cy, float x, float y);
  Path &CubicTo(float c1x, float c1y, float c2x, float c2y, float x, float y);
  Path &ArcTo(float rx, float ry, float rot, bool large, bool sweep, float x, float y);
  Path &Close();
};

// Path from SVG path data (commands M L H V Q C A Z in both cases), moved by (dx, dy).
Path ParseSvgPath(const char *d, float dx = 0, float dy = 0);

// Stroke ends and joins are round.
class Canvas {
 public:
  virtual ~Canvas() = default;

  // Device pixels per page unit.
  virtual float Scale() const = 0;

  virtual void Clear(Color c) = 0;
  virtual void FillRect(const Rect &r, float radius, Color c) = 0;
  virtual void StrokeRect(const Rect &r, float radius, Color c, float width) = 0;
  virtual void FillCircle(float cx, float cy, float r, Color c) = 0;
  virtual void StrokeCircle(float cx, float cy, float r, Color c, float width) = 0;
  // Arc of the circle (cx, cy, r) from angle a0 to a1, clockwise when a1 > a0.
  virtual void StrokeArc(float cx, float cy, float r, float a0_deg, float a1_deg, Color c, float width) = 0;
  virtual void FillPath(const Path &p, Color c) = 0;
  virtual void StrokePath(const Path &p, Color c, float width) = 0;
  virtual void Line(float x0, float y0, float x1, float y1, Color c, float width) = 0;

  // One line of text. x is the left edge, the centre or the right edge after align.
  virtual void Text(float x, float baseline, const std::string &s, Type t, Color c, Align align) = 0;
  // Advance width of one line of text in page units.
  virtual float MeasureText(const std::string &s, Type t) = 0;

  // Clip rectangles nest; drawing outside the innermost one is dropped.
  virtual void PushClip(const Rect &r) = 0;
  virtual void PopClip() = 0;
};

// Canvas that measures text and draws nothing (layout and hit tests outside a frame): canvas_d2d.cpp (DirectWrite)
// or canvas_soft.cpp (DefaultFonts()).
Canvas &MeasureCanvas();

}  // namespace ui
}  // namespace lhsync
