#include "ui/recording_canvas.h"

namespace lhsync {
namespace ui {

RecordingCanvas::RecordingCanvas(std::function<float(const std::string &, Type)> measure)
    : measure_(std::move(measure)) {}

void RecordingCanvas::Clear(Color c) {
  DrawOp op{DrawOp::Clear};
  op.color = c;
  ops_.push_back(op);
}

void RecordingCanvas::FillRect(const Rect &r, float radius, Color c) {
  DrawOp op{DrawOp::FillRect};
  op.rect = r;
  op.radius = radius;
  op.color = c;
  ops_.push_back(op);
}

void RecordingCanvas::StrokeRect(const Rect &r, float radius, Color c, float width) {
  DrawOp op{DrawOp::StrokeRect};
  op.rect = r;
  op.radius = radius;
  op.color = c;
  op.width = width;
  ops_.push_back(op);
}

void RecordingCanvas::FillCircle(float cx, float cy, float r, Color c) {
  DrawOp op{DrawOp::FillCircle};
  op.x = cx;
  op.y = cy;
  op.radius = r;
  op.rect = Rect{cx - r, cy - r, 2 * r, 2 * r};
  op.color = c;
  ops_.push_back(op);
}

void RecordingCanvas::StrokeCircle(float cx, float cy, float r, Color c, float width) {
  DrawOp op{DrawOp::StrokeCircle};
  op.x = cx;
  op.y = cy;
  op.radius = r;
  op.rect = Rect{cx - r, cy - r, 2 * r, 2 * r};
  op.color = c;
  op.width = width;
  ops_.push_back(op);
}

void RecordingCanvas::StrokeArc(float cx, float cy, float r, float a0_deg, float a1_deg, Color c, float width) {
  DrawOp op{DrawOp::StrokeArc};
  op.x = cx;
  op.y = cy;
  op.radius = r;
  op.x1 = a0_deg;
  op.y1 = a1_deg;
  op.color = c;
  op.width = width;
  ops_.push_back(op);
}

void RecordingCanvas::FillPath(const Path &p, Color c) {
  DrawOp op{DrawOp::FillPath};
  op.path = p;
  op.color = c;
  ops_.push_back(op);
}

void RecordingCanvas::StrokePath(const Path &p, Color c, float width) {
  DrawOp op{DrawOp::StrokePath};
  op.path = p;
  op.color = c;
  op.width = width;
  ops_.push_back(op);
}

void RecordingCanvas::Line(float x0, float y0, float x1, float y1, Color c, float width) {
  DrawOp op{DrawOp::Line};
  op.x = x0;
  op.y = y0;
  op.x1 = x1;
  op.y1 = y1;
  op.color = c;
  op.width = width;
  ops_.push_back(op);
}

void RecordingCanvas::Text(float x, float baseline, const std::string &s, Type t, Color c, Align align) {
  DrawOp op{DrawOp::Text};
  op.x = x;
  op.y = baseline;
  op.text = s;
  op.type = t;
  op.color = c;
  op.align = align;
  ops_.push_back(op);
}

float RecordingCanvas::MeasureText(const std::string &s, Type t) {
  if (measure_) return measure_(s, t);
  return 0.5f * TypeSize(t) * (float)s.size();
}

void RecordingCanvas::PushClip(const Rect &r) {
  DrawOp op{DrawOp::PushClip};
  op.rect = r;
  ops_.push_back(op);
}

void RecordingCanvas::PopClip() { ops_.push_back(DrawOp{DrawOp::PopClip}); }

const DrawOp *RecordingCanvas::FindText(const std::string &s) const {
  for (auto &op : ops_)
    if (op.kind == DrawOp::Text && op.text == s) return &op;
  return nullptr;
}

std::vector<const DrawOp *> RecordingCanvas::All(DrawOp::Kind k) const {
  std::vector<const DrawOp *> out;
  for (auto &op : ops_)
    if (op.kind == k) out.push_back(&op);
  return out;
}

}  // namespace ui
}  // namespace lhsync
