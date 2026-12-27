// A canvas that records its calls. Used by the layout tests and by hit tests without a display.
#pragma once
#include <functional>
#include <string>
#include <vector>

#include "ui/canvas.h"

namespace lhsync {
namespace ui {

struct DrawOp {
  enum Kind { Clear, FillRect, StrokeRect, FillCircle, StrokeCircle, StrokeArc, FillPath, StrokePath, Line, Text,
              PushClip, PopClip };
  explicit DrawOp(Kind k) : kind(k) {}
  Kind kind;
  Rect rect;              // FillRect, StrokeRect, PushClip; circles: the bounding square
  float radius = 0;       // rectangles: corner radius; circles and arcs: radius
  float width = 0;        // strokes
  float x = 0, y = 0;     // Text: anchor and baseline; circles and arcs: centre; Line: start
  float x1 = 0, y1 = 0;   // Line: end; StrokeArc: start and end angle
  Color color;
  std::string text;
  Type type = Type::Body;
  Align align = Align::Left;
  Path path;
};

class RecordingCanvas : public Canvas {
 public:
  // Measure: text width in page units. Default: 0.5 x the type size per byte of UTF-8.
  explicit RecordingCanvas(std::function<float(const std::string &, Type)> measure = nullptr);

  float Scale() const override { return 1; }
  void Clear(Color c) override;
  void FillRect(const Rect &r, float radius, Color c) override;
  void StrokeRect(const Rect &r, float radius, Color c, float width) override;
  void FillCircle(float cx, float cy, float r, Color c) override;
  void StrokeCircle(float cx, float cy, float r, Color c, float width) override;
  void StrokeArc(float cx, float cy, float r, float a0_deg, float a1_deg, Color c, float width) override;
  void FillPath(const Path &p, Color c) override;
  void StrokePath(const Path &p, Color c, float width) override;
  void Line(float x0, float y0, float x1, float y1, Color c, float width) override;
  void Text(float x, float baseline, const std::string &s, Type t, Color c, Align align) override;
  float MeasureText(const std::string &s, Type t) override;
  void PushClip(const Rect &r) override;
  void PopClip() override;

  const std::vector<DrawOp> &ops() const { return ops_; }
  void Reset() { ops_.clear(); }
  // The first Text op with this string, or nullptr.
  const DrawOp *FindText(const std::string &s) const;
  // Every op of a kind.
  std::vector<const DrawOp *> All(DrawOp::Kind k) const;

 private:
  std::function<float(const std::string &, Type)> measure_;
  std::vector<DrawOp> ops_;
};

}  // namespace ui
}  // namespace lhsync
