// Direct2D and DirectWrite backend of ui/canvas.h.
#include "ui/canvas_d2d.h"

#include <windows.h>
#include <d2d1.h>
#include <dwrite.h>
#include <dxgi.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <cmath>
#include <string>
#include <vector>

#include "ui/offscreen.h"

using Microsoft::WRL::ComPtr;

namespace lhsync {
namespace ui {

namespace {

constexpr float kPi = 3.14159265358979f;

std::wstring Wide(const std::string &s) {
  if (s.empty()) return std::wstring();
  int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
  std::wstring w((size_t)n, L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &w[0], n);
  return w;
}

// Process-wide factories, created on first use.
struct Factories {
  ComPtr<ID2D1Factory> d2d;
  ComPtr<IDWriteFactory> dwrite;
  ComPtr<IWICImagingFactory> wic;
  ComPtr<ID2D1StrokeStyle> round;
  const wchar_t *text_face = L"Segoe UI";
  const wchar_t *display_face = L"Segoe UI";
  bool ok = false;
};

bool HasFamily(IDWriteFactory *f, const wchar_t *name) {
  ComPtr<IDWriteFontCollection> fc;
  if (FAILED(f->GetSystemFontCollection(&fc, FALSE))) return false;
  UINT32 index = 0;
  BOOL exists = FALSE;
  return SUCCEEDED(fc->FindFamilyName(name, &index, &exists)) && exists;
}

Factories &F() {
  static Factories f = [] {
    Factories x;
    HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    (void)hr;  // S_FALSE or RPC_E_CHANGED_MODE: COM is already initialised on this thread
    D2D1_FACTORY_OPTIONS opts = {};
    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, __uuidof(ID2D1Factory), &opts,
                                 reinterpret_cast<void **>(x.d2d.GetAddressOf()))))
      return x;
    if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                   reinterpret_cast<IUnknown **>(x.dwrite.GetAddressOf()))))
      return x;
    CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&x.wic));
    D2D1_STROKE_STYLE_PROPERTIES sp = D2D1::StrokeStyleProperties(
        D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_LINE_JOIN_ROUND);
    x.d2d->CreateStrokeStyle(sp, nullptr, 0, &x.round);
    if (HasFamily(x.dwrite.Get(), L"Segoe UI Variable Text")) x.text_face = L"Segoe UI Variable Text";
    if (HasFamily(x.dwrite.Get(), L"Segoe UI Variable Display")) x.display_face = L"Segoe UI Variable Display";
    x.ok = true;
    return x;
  }();
  return f;
}

D2D1_COLOR_F ToD2D(Color c) { return D2D1::ColorF(c.r / 255.0f, c.g / 255.0f, c.b / 255.0f, c.a / 255.0f); }

D2D1_ROUNDED_RECT RR(const Rect &r, float radius) {
  return D2D1::RoundedRect(D2D1::RectF(r.x, r.y, r.Right(), r.Bottom()), radius, radius);
}

// Canvas over any ID2D1RenderTarget.
class D2DCanvas : public Canvas {
 public:
  void Attach(ID2D1RenderTarget *rt, float scale) {
    if (rt != rt_) {
      brush_.Reset();
      rt_ = rt;
    }
    scale_ = scale;
    if (!brush_) rt_->CreateSolidColorBrush(D2D1::ColorF(0, 0, 0, 1), &brush_);
    rt_->SetTransform(D2D1::Matrix3x2F::Scale(scale, scale));
    rt_->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    rt_->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
  }
  void Detach() {
    brush_.Reset();
    rt_ = nullptr;
  }

  float Scale() const override { return scale_; }

  void Clear(Color c) override { rt_->Clear(ToD2D(c)); }

  void FillRect(const Rect &r, float radius, Color c) override {
    if (radius <= 0)
      rt_->FillRectangle(D2D1::RectF(r.x, r.y, r.Right(), r.Bottom()), Brush(c));
    else
      rt_->FillRoundedRectangle(RR(r, radius), Brush(c));
  }

  void StrokeRect(const Rect &r, float radius, Color c, float width) override {
    if (radius <= 0)
      rt_->DrawRectangle(D2D1::RectF(r.x, r.y, r.Right(), r.Bottom()), Brush(c), width, F().round.Get());
    else
      rt_->DrawRoundedRectangle(RR(r, radius), Brush(c), width, F().round.Get());
  }

  void FillCircle(float cx, float cy, float r, Color c) override {
    rt_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), r, r), Brush(c));
  }

  void StrokeCircle(float cx, float cy, float r, Color c, float width) override {
    rt_->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), r, r), Brush(c), width, F().round.Get());
  }

  void StrokeArc(float cx, float cy, float r, float a0, float a1, Color c, float width) override {
    float sweep = a1 - a0;
    if (std::fabs(sweep) >= 360) {
      StrokeCircle(cx, cy, r, c, width);
      return;
    }
    auto pt = [&](float a) {
      float t = a * kPi / 180.0f;
      return D2D1::Point2F(cx + r * std::cos(t), cy + r * std::sin(t));
    };
    ComPtr<ID2D1PathGeometry> g;
    ComPtr<ID2D1GeometrySink> s;
    if (FAILED(F().d2d->CreatePathGeometry(&g)) || FAILED(g->Open(&s))) return;
    s->BeginFigure(pt(a0), D2D1_FIGURE_BEGIN_HOLLOW);
    s->AddArc(D2D1::ArcSegment(pt(a1), D2D1::SizeF(r, r), 0,
                               sweep > 0 ? D2D1_SWEEP_DIRECTION_CLOCKWISE : D2D1_SWEEP_DIRECTION_COUNTER_CLOCKWISE,
                               std::fabs(sweep) > 180 ? D2D1_ARC_SIZE_LARGE : D2D1_ARC_SIZE_SMALL));
    s->EndFigure(D2D1_FIGURE_END_OPEN);
    s->Close();
    rt_->DrawGeometry(g.Get(), Brush(c), width, F().round.Get());
  }

  void FillPath(const Path &p, Color c) override {
    ComPtr<ID2D1PathGeometry> g = Geometry(p, true);
    if (g) rt_->FillGeometry(g.Get(), Brush(c));
  }

  void StrokePath(const Path &p, Color c, float width) override {
    ComPtr<ID2D1PathGeometry> g = Geometry(p, false);
    if (g) rt_->DrawGeometry(g.Get(), Brush(c), width, F().round.Get());
  }

  void Line(float x0, float y0, float x1, float y1, Color c, float width) override {
    rt_->DrawLine(D2D1::Point2F(x0, y0), D2D1::Point2F(x1, y1), Brush(c), width, F().round.Get());
  }

  void Text(float x, float baseline, const std::string &s, Type t, Color c, Align align) override {
    if (s.empty()) return;
    std::wstring w = Wide(s);
    ComPtr<IDWriteTextLayout> layout;
    if (FAILED(F().dwrite->CreateTextLayout(w.c_str(), (UINT32)w.size(), Format(t), 100000.0f, 1000.0f, &layout)))
      return;
    DWRITE_LINE_METRICS lm[1];
    UINT32 lines = 0;
    layout->GetLineMetrics(lm, 1, &lines);
    DWRITE_TEXT_METRICS tm;
    layout->GetMetrics(&tm);
    float left = x;
    if (align == Align::Center) left = x - tm.widthIncludingTrailingWhitespace / 2;
    if (align == Align::Right) left = x - tm.widthIncludingTrailingWhitespace;
    rt_->DrawTextLayout(D2D1::Point2F(left, baseline - (lines ? lm[0].baseline : 0)), layout.Get(), Brush(c),
                        D2D1_DRAW_TEXT_OPTIONS_NONE);
  }

  float MeasureText(const std::string &s, Type t) override { return Measure(s, t); }

  // Static measuring, also used without a render target.
  static float Measure(const std::string &s, Type t) {
    if (s.empty() || !F().ok) return 0;
    std::wstring w = Wide(s);
    ComPtr<IDWriteTextLayout> layout;
    if (FAILED(F().dwrite->CreateTextLayout(w.c_str(), (UINT32)w.size(), Format(t), 100000.0f, 1000.0f, &layout)))
      return 0;
    DWRITE_TEXT_METRICS tm;
    layout->GetMetrics(&tm);
    return tm.widthIncludingTrailingWhitespace;
  }

  void PushClip(const Rect &r) override {
    rt_->PushAxisAlignedClip(D2D1::RectF(r.x, r.y, r.Right(), r.Bottom()), D2D1_ANTIALIAS_MODE_ALIASED);
  }

  void PopClip() override { rt_->PopAxisAlignedClip(); }

 private:
  ID2D1Brush *Brush(Color c) {
    brush_->SetColor(ToD2D(c));
    return brush_.Get();
  }

  static IDWriteTextFormat *Format(Type t) {
    static ComPtr<IDWriteTextFormat> formats[4];
    int i = (int)t;
    if (!formats[i]) {
      const wchar_t *face = TypeDisplayFace(t) ? F().display_face : F().text_face;
      DWRITE_FONT_WEIGHT weight = TypeWeight(t) >= 600 ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_NORMAL;
      F().dwrite->CreateTextFormat(face, nullptr, weight, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                   TypeSize(t), L"en-us", &formats[i]);
      if (formats[i]) formats[i]->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    }
    return formats[i].Get();
  }

  ComPtr<ID2D1PathGeometry> Geometry(const Path &p, bool filled) {
    ComPtr<ID2D1PathGeometry> g;
    ComPtr<ID2D1GeometrySink> s;
    if (FAILED(F().d2d->CreatePathGeometry(&g)) || FAILED(g->Open(&s))) return nullptr;
    bool open = false;
    D2D1_POINT_2F start = D2D1::Point2F(0, 0), cur = start;
    D2D1_FIGURE_BEGIN begin = filled ? D2D1_FIGURE_BEGIN_FILLED : D2D1_FIGURE_BEGIN_HOLLOW;
    auto ensure = [&]() {
      if (!open) {
        s->BeginFigure(cur, begin);
        start = cur;
        open = true;
      }
    };
    for (const PathSeg &seg : p.segs) {
      D2D1_POINT_2F to = D2D1::Point2F(seg.x, seg.y);
      switch (seg.kind) {
        case PathSeg::Move:
          if (open) s->EndFigure(D2D1_FIGURE_END_OPEN);
          open = false;
          cur = to;
          break;
        case PathSeg::Line:
          ensure();
          s->AddLine(to);
          cur = to;
          break;
        case PathSeg::Quad:
          ensure();
          s->AddQuadraticBezier(D2D1::QuadraticBezierSegment(D2D1::Point2F(seg.x1, seg.y1), to));
          cur = to;
          break;
        case PathSeg::Cubic:
          ensure();
          s->AddBezier(D2D1::BezierSegment(D2D1::Point2F(seg.x1, seg.y1), D2D1::Point2F(seg.x2, seg.y2), to));
          cur = to;
          break;
        case PathSeg::Arc:
          ensure();
          s->AddArc(D2D1::ArcSegment(to, D2D1::SizeF(seg.rx, seg.ry), seg.rot,
                                     seg.sweep ? D2D1_SWEEP_DIRECTION_CLOCKWISE : D2D1_SWEEP_DIRECTION_COUNTER_CLOCKWISE,
                                     seg.large ? D2D1_ARC_SIZE_LARGE : D2D1_ARC_SIZE_SMALL));
          cur = to;
          break;
        case PathSeg::Close:
          if (open) s->EndFigure(D2D1_FIGURE_END_CLOSED);
          open = false;
          cur = start;
          break;
      }
    }
    if (open) s->EndFigure(D2D1_FIGURE_END_OPEN);
    if (FAILED(s->Close())) return nullptr;
    return g;
  }

  ID2D1RenderTarget *rt_ = nullptr;
  ComPtr<ID2D1SolidColorBrush> brush_;
  float scale_ = 1;
};

class D2DMeasureCanvas : public Canvas {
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
  float MeasureText(const std::string &s, Type t) override { return D2DCanvas::Measure(s, t); }
  void PushClip(const Rect &) override {}
  void PopClip() override {}
};

// ---------------------------------------------------------------------------------------------------------------------

class D2DWindowTarget : public WindowTarget {
 public:
  explicit D2DWindowTarget(HWND hwnd) : hwnd_(hwnd) {}

  void Resize(int width, int height) override {
    if (rt_) rt_->Resize(D2D1::SizeU((UINT32)width, (UINT32)height));
  }

  Canvas &Begin(float scale) override {
    if (!rt_) Create();
    rt_->BeginDraw();
    canvas_.Attach(rt_.Get(), scale);
    return canvas_;
  }

  bool End() override {
    HRESULT hr = rt_->EndDraw();
    if (hr == D2DERR_RECREATE_TARGET) {
      canvas_.Detach();
      rt_.Reset();
      return false;
    }
    return SUCCEEDED(hr);
  }

 private:
  void Create() {
    RECT rc;
    GetClientRect(hwnd_, &rc);
    D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties();
    props.dpiX = props.dpiY = 96.0f;  // one DIP is one device pixel; Begin's scale maps units to pixels
    F().d2d->CreateHwndRenderTarget(
        props, D2D1::HwndRenderTargetProperties(hwnd_, D2D1::SizeU((UINT32)(rc.right - rc.left), (UINT32)(rc.bottom - rc.top))),
        &rt_);
  }

  HWND hwnd_;
  ComPtr<ID2D1HwndRenderTarget> rt_;
  D2DCanvas canvas_;
};

class D2DSurfaceTarget : public SurfaceTarget {
 public:
  explicit D2DSurfaceTarget(ComPtr<ID2D1RenderTarget> rt) : rt_(std::move(rt)) {}
  Canvas &Begin(float scale) override {
    rt_->BeginDraw();
    canvas_.Attach(rt_.Get(), scale);
    return canvas_;
  }
  bool End() override { return SUCCEEDED(rt_->EndDraw()); }

 private:
  ComPtr<ID2D1RenderTarget> rt_;
  D2DCanvas canvas_;
};

class D2DOffscreenTarget : public OffscreenTarget {
 public:
  D2DOffscreenTarget(int w, int h, float scale) : w_(w), h_(h), scale_(scale) {}

  bool Create() {
    if (!F().ok || !F().wic) return false;
    if (FAILED(F().wic->CreateBitmap((UINT)w_, (UINT)h_, GUID_WICPixelFormat32bppPBGRA, WICBitmapCacheOnLoad,
                                     &bitmap_)))
      return false;
    D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties(
        D2D1_RENDER_TARGET_TYPE_DEFAULT, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
        96.0f, 96.0f);
    return SUCCEEDED(F().d2d->CreateWicBitmapRenderTarget(bitmap_.Get(), props, &rt_));
  }

  Canvas &Begin() override {
    rt_->BeginDraw();
    canvas_.Attach(rt_.Get(), scale_);
    return canvas_;
  }

  bool End() override { return SUCCEEDED(rt_->EndDraw()); }

  bool SavePng(const std::string &path) override {
    std::wstring wpath = Wide(path);
    ComPtr<IWICStream> stream;
    ComPtr<IWICBitmapEncoder> enc;
    ComPtr<IWICBitmapFrameEncode> frame;
    if (FAILED(F().wic->CreateStream(&stream)) || FAILED(stream->InitializeFromFilename(wpath.c_str(), GENERIC_WRITE)))
      return false;
    if (FAILED(F().wic->CreateEncoder(GUID_ContainerFormatPng, nullptr, &enc)) ||
        FAILED(enc->Initialize(stream.Get(), WICBitmapEncoderNoCache)) || FAILED(enc->CreateNewFrame(&frame, nullptr)) ||
        FAILED(frame->Initialize(nullptr)) || FAILED(frame->SetSize((UINT)w_, (UINT)h_)))
      return false;
    WICPixelFormatGUID fmt = GUID_WICPixelFormat32bppBGRA;
    if (FAILED(frame->SetPixelFormat(&fmt))) return false;
    if (FAILED(frame->WriteSource(bitmap_.Get(), nullptr))) return false;
    return SUCCEEDED(frame->Commit()) && SUCCEEDED(enc->Commit());
  }

  bool Pixels(std::vector<uint8_t> &bgra) override {
    bgra.assign((size_t)w_ * h_ * 4, 0);
    return SUCCEEDED(bitmap_->CopyPixels(nullptr, (UINT)w_ * 4, (UINT)bgra.size(), bgra.data()));
  }

  int Width() const override { return w_; }
  int Height() const override { return h_; }

 private:
  int w_, h_;
  float scale_;
  ComPtr<IWICBitmap> bitmap_;
  ComPtr<ID2D1RenderTarget> rt_;
  D2DCanvas canvas_;
};

}  // namespace

std::unique_ptr<WindowTarget> CreateWindowTarget(HWND__ *hwnd) {
  if (!F().ok) return nullptr;
  return std::unique_ptr<WindowTarget>(new D2DWindowTarget(hwnd));
}

std::unique_ptr<SurfaceTarget> CreateSurfaceTarget(IDXGISurface *surface) {
  if (!F().ok || !surface) return nullptr;
  D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties(
      D2D1_RENDER_TARGET_TYPE_DEFAULT, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
      96.0f, 96.0f);
  ComPtr<ID2D1RenderTarget> rt;
  if (FAILED(F().d2d->CreateDxgiSurfaceRenderTarget(surface, &props, &rt))) return nullptr;
  return std::unique_ptr<SurfaceTarget>(new D2DSurfaceTarget(rt));
}

std::unique_ptr<OffscreenTarget> CreateOffscreenTarget(int width, int height, float scale) {
  std::unique_ptr<D2DOffscreenTarget> t(new D2DOffscreenTarget(width, height, scale));
  if (!t->Create()) return nullptr;
  return std::unique_ptr<OffscreenTarget>(t.release());
}

Canvas &MeasureCanvas() {
  static D2DMeasureCanvas c;
  return c;
}


}  // namespace ui
}  // namespace lhsync
