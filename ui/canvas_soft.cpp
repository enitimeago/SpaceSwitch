// PlutoVG backend of ui/canvas.h.
#include "ui/canvas_soft.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <mutex>
#include <system_error>

#include "third_party/plutovg/include/plutovg.h"
#include "ui/offscreen.h"

namespace lhsync {
namespace ui {

namespace {

namespace fs = std::filesystem;

constexpr float kPi = 3.14159265358979f;
constexpr int kMaxFontDepth = 6;  // folder levels below a font folder

struct Family {
  const char *name;
  std::vector<const char *> regular;
  std::vector<const char *> semibold;  // in order: SemiBold, then Bold
};

const std::vector<Family> &Families() {
  static const std::vector<Family> f = {
      {"Liberation Sans", {"LiberationSans-Regular.ttf"}, {"LiberationSans-SemiBold.ttf", "LiberationSans-Bold.ttf"}},
      {"DejaVu Sans", {"DejaVuSans.ttf"}, {"DejaVuSans-SemiBold.ttf", "DejaVuSans-Bold.ttf"}},
      {"Noto Sans",
       {"NotoSans-Regular.ttf", "NotoSans-Regular.otf"},
       {"NotoSans-SemiBold.ttf", "NotoSans-SemiBold.otf", "NotoSans-Bold.ttf", "NotoSans-Bold.otf"}},
  };
  return f;
}

// File name -> path of every .ttf and .otf below dirs; the first folder that holds a name wins.
std::map<std::string, std::string> ScanFonts(const std::vector<std::string> &dirs) {
  std::map<std::string, std::string> out;
  for (const std::string &d : dirs) {
    std::error_code ec;
    if (d.empty() || !fs::is_directory(d, ec)) continue;
    fs::recursive_directory_iterator it(d, fs::directory_options::skip_permission_denied, ec), end;
    for (; !ec && it != end; it.increment(ec)) {
      if (it.depth() > kMaxFontDepth) {
        it.disable_recursion_pending();
        continue;
      }
      std::error_code fe;
      if (!it->is_regular_file(fe)) continue;
      std::string ext = it->path().extension().string();
      if (ext != ".ttf" && ext != ".otf") continue;
      out.emplace(it->path().filename().string(), it->path().string());
    }
  }
  return out;
}

void *LoadFace(const std::string &path) {
  if (path.empty()) return nullptr;
  return plutovg_font_face_load_from_file(path.c_str(), 0);
}

// Byte length of the UTF-8 sequence that starts with c (1 for a stray byte).
size_t Utf8Len(unsigned char c) {
  if (c >= 0xF0 && c <= 0xF7) return 4;
  if (c >= 0xE0) return c <= 0xEF ? 3 : 1;
  if (c >= 0xC2) return 2;
  return 1;
}

size_t CodePoints(const std::string &s) {
  size_t n = 0;
  for (size_t i = 0; i < s.size(); i += Utf8Len((unsigned char)s[i])) n++;
  return n;
}

void SetColor(plutovg_canvas_t *c, Color col) {
  plutovg_canvas_set_rgba(c, col.r / 255.0f, col.g / 255.0f, col.b / 255.0f, col.a / 255.0f);
}

class SoftCanvas : public Canvas {
 public:
  SoftCanvas(plutovg_surface_t *surface, std::shared_ptr<SoftFonts> fonts)
      : surface_(surface), canvas_(plutovg_canvas_create(surface)), fonts_(std::move(fonts)) {}
  ~SoftCanvas() override { plutovg_canvas_destroy(canvas_); }
  SoftCanvas(const SoftCanvas &) = delete;
  SoftCanvas &operator=(const SoftCanvas &) = delete;

  void Begin(float scale) {
    while (depth_ > 0) PopClip();
    scale_ = scale;
    plutovg_canvas_reset_matrix(canvas_);
    plutovg_canvas_scale(canvas_, scale, scale);
    plutovg_canvas_set_line_cap(canvas_, PLUTOVG_LINE_CAP_ROUND);
    plutovg_canvas_set_line_join(canvas_, PLUTOVG_LINE_JOIN_ROUND);
    plutovg_canvas_set_operator(canvas_, PLUTOVG_OPERATOR_SRC_OVER);
    plutovg_canvas_set_fill_rule(canvas_, PLUTOVG_FILL_RULE_NON_ZERO);
  }

  void End() {
    while (depth_ > 0) PopClip();
  }

  float Scale() const override { return scale_; }

  void Clear(Color c) override {
    if (depth_ == 0) {
      plutovg_color_t col;
      plutovg_color_init_rgba8(&col, c.r, c.g, c.b, c.a);
      plutovg_surface_clear(surface_, &col);
      return;
    }
    plutovg_canvas_set_operator(canvas_, PLUTOVG_OPERATOR_SRC);
    SetColor(canvas_, c);
    plutovg_canvas_paint(canvas_);
    plutovg_canvas_set_operator(canvas_, PLUTOVG_OPERATOR_SRC_OVER);
  }

  void FillRect(const Rect &r, float radius, Color c) override {
    if (r.w <= 0 || r.h <= 0) return;
    plutovg_canvas_new_path(canvas_);
    if (radius <= 0)
      plutovg_canvas_rect(canvas_, r.x, r.y, r.w, r.h);
    else
      plutovg_canvas_round_rect(canvas_, r.x, r.y, r.w, r.h, radius, radius);
    SetColor(canvas_, c);
    plutovg_canvas_fill(canvas_);
  }

  void StrokeRect(const Rect &r, float radius, Color c, float width) override {
    plutovg_canvas_new_path(canvas_);
    if (radius <= 0)
      plutovg_canvas_rect(canvas_, r.x, r.y, r.w, r.h);
    else
      plutovg_canvas_round_rect(canvas_, r.x, r.y, r.w, r.h, radius, radius);
    Stroke(c, width);
  }

  void FillCircle(float cx, float cy, float r, Color c) override {
    plutovg_canvas_new_path(canvas_);
    plutovg_canvas_circle(canvas_, cx, cy, r);
    SetColor(canvas_, c);
    plutovg_canvas_fill(canvas_);
  }

  void StrokeCircle(float cx, float cy, float r, Color c, float width) override {
    plutovg_canvas_new_path(canvas_);
    plutovg_canvas_circle(canvas_, cx, cy, r);
    Stroke(c, width);
  }

  void StrokeArc(float cx, float cy, float r, float a0, float a1, Color c, float width) override {
    float sweep = a1 - a0;
    if (std::fabs(sweep) >= 360) {
      StrokeCircle(cx, cy, r, c, width);
      return;
    }
    plutovg_canvas_new_path(canvas_);
    float t0 = a0 * kPi / 180.0f, t1 = a1 * kPi / 180.0f;
    plutovg_canvas_move_to(canvas_, cx + r * std::cos(t0), cy + r * std::sin(t0));
    // Page y grows downwards: increasing angles run clockwise on the page.
    plutovg_canvas_arc(canvas_, cx, cy, r, t0, t1, sweep < 0);
    Stroke(c, width);
  }

  void FillPath(const Path &p, Color c) override {
    plutovg_canvas_new_path(canvas_);
    AddPath(p);
    SetColor(canvas_, c);
    // Even-odd, the fill mode of a Direct2D path geometry.
    plutovg_canvas_set_fill_rule(canvas_, PLUTOVG_FILL_RULE_EVEN_ODD);
    plutovg_canvas_fill(canvas_);
    plutovg_canvas_set_fill_rule(canvas_, PLUTOVG_FILL_RULE_NON_ZERO);
  }

  void StrokePath(const Path &p, Color c, float width) override {
    plutovg_canvas_new_path(canvas_);
    AddPath(p);
    Stroke(c, width);
  }

  void Line(float x0, float y0, float x1, float y1, Color c, float width) override {
    plutovg_canvas_new_path(canvas_);
    plutovg_canvas_move_to(canvas_, x0, y0);
    plutovg_canvas_line_to(canvas_, x1, y1);
    Stroke(c, width);
  }

  void Text(float x, float baseline, const std::string &s, Type t, Color c, Align align) override {
    if (s.empty() || !fonts_) return;
    auto *face = static_cast<plutovg_font_face_t *>(fonts_->Face(t));
    if (!face) return;
    float w = fonts_->Measure(s, t);
    float left = align == Align::Center ? x - w / 2 : align == Align::Right ? x - w : x;
    plutovg_canvas_new_path(canvas_);
    plutovg_canvas_set_font(canvas_, face, TypeSize(t));
    SetColor(canvas_, c);
    plutovg_canvas_fill_text(canvas_, s.data(), (int)s.size(), PLUTOVG_TEXT_ENCODING_UTF8, left, baseline);
  }

  float MeasureText(const std::string &s, Type t) override { return fonts_ ? fonts_->Measure(s, t) : 0; }

  // Axis-aligned clip on whole device pixels, as Direct2D's aliased clip.
  void PushClip(const Rect &r) override {
    plutovg_canvas_save(canvas_);
    float x0 = std::round(r.x * scale_), y0 = std::round(r.y * scale_);
    float x1 = std::round(r.Right() * scale_), y1 = std::round(r.Bottom() * scale_);
    plutovg_canvas_reset_matrix(canvas_);
    plutovg_canvas_clip_rect(canvas_, x0, y0, std::max(0.0f, x1 - x0), std::max(0.0f, y1 - y0));
    plutovg_canvas_scale(canvas_, scale_, scale_);
    depth_++;
  }

  void PopClip() override {
    if (depth_ == 0) return;
    plutovg_canvas_restore(canvas_);
    depth_--;
  }

 private:
  void Stroke(Color c, float width) {
    SetColor(canvas_, c);
    plutovg_canvas_set_line_width(canvas_, width);
    plutovg_canvas_stroke(canvas_);
  }

  void AddPath(const Path &p) {
    float sx = 0, sy = 0;
    bool open = false;
    for (const PathSeg &s : p.segs) {
      switch (s.kind) {
        case PathSeg::Move:
          plutovg_canvas_move_to(canvas_, s.x, s.y);
          sx = s.x;
          sy = s.y;
          open = true;
          break;
        case PathSeg::Line:
          if (!open) plutovg_canvas_move_to(canvas_, sx, sy), open = true;
          plutovg_canvas_line_to(canvas_, s.x, s.y);
          break;
        case PathSeg::Quad:
          if (!open) plutovg_canvas_move_to(canvas_, sx, sy), open = true;
          plutovg_canvas_quad_to(canvas_, s.x1, s.y1, s.x, s.y);
          break;
        case PathSeg::Cubic:
          if (!open) plutovg_canvas_move_to(canvas_, sx, sy), open = true;
          plutovg_canvas_cubic_to(canvas_, s.x1, s.y1, s.x2, s.y2, s.x, s.y);
          break;
        case PathSeg::Arc:
          if (!open) plutovg_canvas_move_to(canvas_, sx, sy), open = true;
          plutovg_canvas_arc_to(canvas_, s.rx, s.ry, s.rot * kPi / 180.0f, s.large, s.sweep, s.x, s.y);
          break;
        case PathSeg::Close:
          if (open) plutovg_canvas_close_path(canvas_);
          open = false;
          break;
      }
    }
  }

  plutovg_surface_t *surface_;
  plutovg_canvas_t *canvas_;
  std::shared_ptr<SoftFonts> fonts_;
  float scale_ = 1;
  int depth_ = 0;
};

class SoftTargetImpl : public SoftTarget {
 public:
  explicit SoftTargetImpl(std::shared_ptr<SoftFonts> fonts) : fonts_(std::move(fonts)) {}
  ~SoftTargetImpl() override { Free(); }

  bool Create(int w, int h) {
    Free();
    if (w <= 0 || h <= 0) return false;
    surface_ = plutovg_surface_create(w, h);
    if (!surface_) return false;
    canvas_.reset(new SoftCanvas(surface_, fonts_));
    w_ = w;
    h_ = h;
    return true;
  }

  void Resize(int width, int height) override {
    if (width == w_ && height == h_ && surface_) return;
    Create(width, height);
  }

  Canvas &Begin(float scale) override {
    if (!surface_) Create(1, 1);
    canvas_->Begin(scale);
    return *canvas_;
  }

  bool End() override {
    if (!canvas_) return false;
    canvas_->End();
    return true;
  }

  int Width() const override { return w_; }
  int Height() const override { return h_; }
  const uint8_t *Data() const override { return surface_ ? plutovg_surface_get_data(surface_) : nullptr; }

  bool SavePng(const std::string &path) const override {
    return surface_ && plutovg_surface_write_to_png(surface_, path.c_str());
  }

 private:
  void Free() {
    canvas_.reset();
    if (surface_) plutovg_surface_destroy(surface_);
    surface_ = nullptr;
    w_ = h_ = 0;
  }

  std::shared_ptr<SoftFonts> fonts_;
  plutovg_surface_t *surface_ = nullptr;
  std::unique_ptr<SoftCanvas> canvas_;
  int w_ = 0, h_ = 0;
};

class SoftOffscreen : public OffscreenTarget {
 public:
  SoftOffscreen(std::unique_ptr<SoftTarget> t, float scale) : t_(std::move(t)), scale_(scale) {}
  Canvas &Begin() override { return t_->Begin(scale_); }
  bool End() override { return t_->End(); }
  bool SavePng(const std::string &path) override { return t_->SavePng(path); }
  bool Pixels(std::vector<uint8_t> &bgra) override {
    const uint8_t *d = t_->Data();
    if (!d) return false;
    bgra.assign(d, d + (size_t)t_->Width() * t_->Height() * 4);
    return true;
  }
  int Width() const override { return t_->Width(); }
  int Height() const override { return t_->Height(); }

 private:
  std::unique_ptr<SoftTarget> t_;
  float scale_;
};

class SoftMeasureCanvas : public Canvas {
 public:
  float Scale() const override { return 1; }
  void Clear(Color) override {}
  void FillRect(const Rect &, float, Color) override {}
  void StrokeRect(const Rect &, float, Color, float) override {}
  void FillCircle(float, float, float, Color) override {}
  void StrokeCircle(float, float, float, Color, float) override {}
  void StrokeArc(float, float, float, float, float, Color, float) override {}
  void FillPath(const Path &, Color) override {}
  void StrokePath(const Path &, Color, float) override {}
  void Line(float, float, float, float, Color, float) override {}
  void Text(float, float, const std::string &, Type, Color, Align) override {}
  float MeasureText(const std::string &s, Type t) override { return DefaultFonts()->Measure(s, t); }
  void PushClip(const Rect &) override {}
  void PopClip() override {}
};

}  // namespace

// ---------------------------------------------------------------------------------------------------------------------

std::vector<std::string> FontDirs() {
  std::vector<std::string> dirs;
  if (const char *f = std::getenv("LHSYNC_FONT_DIR"))
    if (*f) dirs.push_back(f);
  for (const char *d : {"/usr/share/fonts", "/usr/local/share/fonts", "/run/host/fonts", "/run/host/usr/share/fonts",
                        "/run/host/usr/local/share/fonts", "/run/host/local-fonts"})
    dirs.push_back(d);
  const char *home = std::getenv("HOME");
  const char *xdg = std::getenv("XDG_DATA_HOME");
  if (xdg && *xdg)
    dirs.push_back(std::string(xdg) + "/fonts");
  else if (home && *home)
    dirs.push_back(std::string(home) + "/.local/share/fonts");
  if (home && *home) dirs.push_back(std::string(home) + "/.fonts");
  return dirs;
}

FontFiles FindFontFiles(const std::vector<std::string> &dirs) {
  FontFiles out;
  std::map<std::string, std::string> found = ScanFonts(dirs);
  auto first = [&](const std::vector<const char *> &names) {
    for (const char *n : names) {
      auto it = found.find(n);
      if (it != found.end()) return it->second;
    }
    return std::string();
  };
  for (const Family &f : Families()) {
    std::string regular = first(f.regular);
    if (regular.empty()) continue;
    out.family = f.name;
    out.regular = regular;
    out.semibold = first(f.semibold);
    if (out.semibold.empty()) out.semibold = regular;
    return out;
  }
  out.error = "no font: Liberation Sans, DejaVu Sans and Noto Sans are absent from the font folders";
  return out;
}

SoftFonts::SoftFonts(const FontFiles &files) : files_(files) {
  if (files_.family.empty()) {
    error_ = files_.error.empty() ? "no font" : files_.error;
    return;
  }
  regular_ = LoadFace(files_.regular);
  if (!regular_) {
    error_ = "font file unreadable: " + files_.regular;
    return;
  }
  semibold_ = files_.semibold == files_.regular ? nullptr : LoadFace(files_.semibold);
}

SoftFonts::~SoftFonts() {
  if (semibold_) plutovg_font_face_destroy(static_cast<plutovg_font_face_t *>(semibold_));
  if (regular_) plutovg_font_face_destroy(static_cast<plutovg_font_face_t *>(regular_));
}

void *SoftFonts::Face(Type t) const {
  if (TypeWeight(t) >= 600 && semibold_) return semibold_;
  return regular_;
}

float SoftFonts::Measure(const std::string &s, Type t) const {
  if (s.empty()) return 0;
  auto *face = static_cast<plutovg_font_face_t *>(Face(t));
  if (!face) return 0.5f * TypeSize(t) * (float)CodePoints(s);
  return plutovg_font_face_text_extents(face, TypeSize(t), s.data(), (int)s.size(), PLUTOVG_TEXT_ENCODING_UTF8,
                                        nullptr);
}

std::shared_ptr<SoftFonts> DefaultFonts() {
  static std::once_flag once;
  static std::shared_ptr<SoftFonts> fonts;
  std::call_once(once, [] { fonts = std::make_shared<SoftFonts>(FindFontFiles(FontDirs())); });
  return fonts;
}

std::unique_ptr<SoftTarget> CreateSoftTarget(int width, int height, std::shared_ptr<SoftFonts> fonts) {
  if (!fonts) fonts = DefaultFonts();
  std::unique_ptr<SoftTargetImpl> t(new SoftTargetImpl(std::move(fonts)));
  if (!t->Create(width, height)) return nullptr;
  return std::unique_ptr<SoftTarget>(t.release());
}

std::unique_ptr<OffscreenTarget> CreateOffscreenTarget(int width, int height, float scale) {
  std::unique_ptr<SoftTarget> t = CreateSoftTarget(width, height);
  if (!t) return nullptr;
  return std::unique_ptr<OffscreenTarget>(new SoftOffscreen(std::move(t), scale));
}

Canvas &MeasureCanvas() {
  static SoftMeasureCanvas c;
  return c;
}

}  // namespace ui
}  // namespace lhsync
