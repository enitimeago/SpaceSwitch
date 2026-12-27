// The preview set through the recording canvas.
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "app/pages/page_app.h"
#include "app/pages/samples.h"
#include "third_party/doctest/doctest.h"
#include "ui/recording_canvas.h"
#include "ui/theme.h"
#ifdef _WIN32
#include "ui/canvas_d2d.h"
#else
#include "ui/canvas_soft.h"
#endif

using namespace lhsync;
using ui::DrawOp;

namespace {

std::string F(float v) {
  char b[32];
  std::snprintf(b, sizeof b, "%.3f", v);
  return b;
}

std::string Col(ui::Color c) {
  char b[16];
  std::snprintf(b, sizeof b, "%02X%02X%02X%02X", c.r, c.g, c.b, c.a);
  return b;
}

std::string OpText(const DrawOp &op) {
  static const char *kNames[] = {"Clear", "FillRect", "StrokeRect", "FillCircle", "StrokeCircle", "StrokeArc",
                                 "FillPath", "StrokePath", "Line", "Text", "PushClip", "PopClip"};
  std::string s = kNames[op.kind];
  s += " r=" + F(op.rect.x) + "," + F(op.rect.y) + "," + F(op.rect.w) + "," + F(op.rect.h);
  s += " rad=" + F(op.radius) + " w=" + F(op.width) + " p=" + F(op.x) + "," + F(op.y) + "," + F(op.x1) + "," +
       F(op.y1) + " c=" + Col(op.color);
  if (op.kind == DrawOp::Text)
    s += " t=" + std::to_string((int)op.type) + " a=" + std::to_string((int)op.align) + " \"" + op.text + "\"";
  for (const ui::PathSeg &g : op.path.segs)
    s += " [" + std::to_string((int)g.kind) + " " + F(g.x) + "," + F(g.y) + "," + F(g.x1) + "," + F(g.y1) + "," +
         F(g.x2) + "," + F(g.y2) + "," + F(g.rx) + "," + F(g.ry) + "," + F(g.rot) + "," + std::to_string(g.large) +
         std::to_string(g.sweep) + "]";
  return s;
}

std::vector<DrawOp> Record(const pages::Sample &s, ui::RecordingCanvas &cv) {
  pages::PageApp app;
  app.ui = s.ui;
  app.page_h = ui::theme::kPageHeight;
  app.Draw(cv, s.model, 0.0);
  return cv.ops();
}

struct Extent {
  float l, r;
};

}  // namespace

TEST_CASE("preview: draw calls with the recording canvas's measure") {
  std::vector<pages::Sample> samples = pages::PreviewSamples("2.0.0");
  CHECK(samples.size() == 83);
  std::string all;
  size_t ops = 0;
  for (const pages::Sample &s : samples) {
    ui::RecordingCanvas cv;
    std::vector<DrawOp> list = Record(s, cv);
    CHECK(!list.empty());
    ops += list.size();
    all += "# " + s.name + "\n";
    for (const DrawOp &op : list) all += OpText(op) + "\n";
  }
  MESSAGE(samples.size() << " pages, " << ops << " draw calls");
  if (const char *out = std::getenv("LHSYNC_PREVIEW_OPS")) {
    FILE *f = std::fopen(out, "wb");
    REQUIRE(f);
    std::fwrite(all.data(), 1, all.size(), f);
    std::fclose(f);
  }
}

TEST_CASE("preview: no text leaves its card or the page, or overlaps another text, with the system's measure") {
  ui::Canvas &measure = ui::MeasureCanvas();
  auto width = [&](const std::string &t, ui::Type type) { return measure.MeasureText(t, type); };
  int texts = 0, problems = 0;
  for (const pages::Sample &s : pages::PreviewSamples("2.0.0")) {
    ui::RecordingCanvas cv(width);
    std::vector<DrawOp> list = Record(s, cv);
    std::vector<ui::Rect> clips;
    struct Placed {
      float baseline, l, r;
      const ui::Rect *card;
      std::string text;
    };
    std::vector<Placed> placed;
    std::vector<ui::Rect> fills;
    fills.reserve(list.size());  // Placed::card points into it
    for (size_t i = 0; i < list.size(); i++) {
      const DrawOp &op = list[i];
      if (op.kind == DrawOp::PushClip) clips.push_back(op.rect);
      if (op.kind == DrawOp::PopClip && !clips.empty()) clips.pop_back();
      if (op.kind == DrawOp::FillRect) fills.push_back(op.rect);
      if (op.kind != DrawOp::Text || op.text.empty()) continue;
      texts++;
      float w = width(op.text, op.type);
      float l = op.align == ui::Align::Left ? op.x : op.align == ui::Align::Center ? op.x - w / 2 : op.x - w;
      float r = l + w;
      for (const ui::Rect &c : clips) {
        l = std::max(l, c.x);
        r = std::min(r, c.Right());
      }
      if (r <= l) continue;  // clipped away
      float my = op.y - ui::TypeSize(op.type) * 0.35f;
      float ax = std::min(std::max(op.x, l), r);
      const ui::Rect *card = nullptr;
      for (const ui::Rect &f : fills)
        if (f.Contains(ax, my) && (!card || f.w * f.h < card->w * card->h)) card = &f;
      std::string where = s.name + ": \"" + op.text + "\"";
      if (card && card->w < ui::theme::kPageWidth - 1) {
        if (l < card->x - 0.5f || r > card->Right() + 0.5f) {
          problems++;
          MESSAGE(where << " spans " << l << ".." << r << ", card " << card->x << ".." << card->Right());
        }
      } else if (l < -0.5f || r > ui::theme::kPageWidth + 0.5f) {
        problems++;
        MESSAGE(where << " spans " << l << ".." << r << " outside the page");
      }
      for (const Placed &p : placed)
        if (std::fabs(p.baseline - op.y) < 0.5f && p.card == card && l < p.r - 0.5f && p.l < r - 0.5f) {
          problems++;
          MESSAGE(where << " overlaps \"" << p.text << "\"");
        }
      placed.push_back(Placed{op.y, l, r, card, op.text});
    }
  }
  MESSAGE(texts << " texts checked");
  CHECK(texts > 0);
  CHECK(problems == 0);
}
