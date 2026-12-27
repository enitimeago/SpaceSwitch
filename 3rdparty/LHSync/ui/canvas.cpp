#include "ui/canvas.h"

#include <cctype>
#include <cstdlib>

namespace lhsync {
namespace ui {

Color Lighten(Color c, float f) {
  auto m = [f](uint8_t v) { return (uint8_t)(v + (255 - v) * f + 0.5f); };
  return Color{m(c.r), m(c.g), m(c.b), c.a};
}

float TypeSize(Type t) {
  switch (t) {
    case Type::Caption: return 17;
    case Type::Body: return 20;
    case Type::StateTitle: return 28;
    case Type::Title: return 40;
  }
  return 20;
}

int TypeWeight(Type t) { return (t == Type::StateTitle || t == Type::Title) ? 600 : 400; }

bool TypeDisplayFace(Type t) { return t == Type::StateTitle || t == Type::Title; }

Path &Path::MoveTo(float x, float y) {
  PathSeg s;
  s.kind = PathSeg::Move;
  s.x = x;
  s.y = y;
  segs.push_back(s);
  return *this;
}

Path &Path::LineTo(float x, float y) {
  PathSeg s;
  s.kind = PathSeg::Line;
  s.x = x;
  s.y = y;
  segs.push_back(s);
  return *this;
}

Path &Path::QuadTo(float cx, float cy, float x, float y) {
  PathSeg s;
  s.kind = PathSeg::Quad;
  s.x1 = cx;
  s.y1 = cy;
  s.x = x;
  s.y = y;
  segs.push_back(s);
  return *this;
}

Path &Path::CubicTo(float c1x, float c1y, float c2x, float c2y, float x, float y) {
  PathSeg s;
  s.kind = PathSeg::Cubic;
  s.x1 = c1x;
  s.y1 = c1y;
  s.x2 = c2x;
  s.y2 = c2y;
  s.x = x;
  s.y = y;
  segs.push_back(s);
  return *this;
}

Path &Path::ArcTo(float rx, float ry, float rot, bool large, bool sweep, float x, float y) {
  PathSeg s;
  s.kind = PathSeg::Arc;
  s.rx = rx;
  s.ry = ry;
  s.rot = rot;
  s.large = large;
  s.sweep = sweep;
  s.x = x;
  s.y = y;
  segs.push_back(s);
  return *this;
}

Path &Path::Close() {
  PathSeg s;
  s.kind = PathSeg::Close;
  segs.push_back(s);
  return *this;
}

namespace {

struct SvgReader {
  const char *p;
  void Skip() {
    while (*p && (isspace((unsigned char)*p) || *p == ',')) p++;
  }
  bool Number(float &v) {
    Skip();
    if (!*p) return false;
    char c = *p;
    if (!(isdigit((unsigned char)c) || c == '-' || c == '+' || c == '.')) return false;
    char *end = nullptr;
    v = strtof(p, &end);
    if (end == p) return false;
    p = end;
    return true;
  }
  // SVG arc flags are single digits that need no separator.
  bool Flag(bool &v) {
    Skip();
    if (*p != '0' && *p != '1') return false;
    v = *p == '1';
    p++;
    return true;
  }
  bool NumberAhead() {
    Skip();
    char c = *p;
    return isdigit((unsigned char)c) || c == '-' || c == '+' || c == '.';
  }
};

}  // namespace

Path ParseSvgPath(const char *d, float dx, float dy) {
  Path out;
  SvgReader r{d};
  float cx = 0, cy = 0;    // current point, path coordinates before the shift
  float sx = 0, sy = 0;    // start of the subpath
  char cmd = 0;
  for (;;) {
    r.Skip();
    if (!*r.p) break;
    if (isalpha((unsigned char)*r.p)) {
      cmd = *r.p++;
    } else if (!cmd || !r.NumberAhead()) {
      break;
    }
    bool rel = islower((unsigned char)cmd) != 0;
    float ox = rel ? cx : 0, oy = rel ? cy : 0;
    switch (toupper((unsigned char)cmd)) {
      case 'M': {
        float x, y;
        if (!r.Number(x) || !r.Number(y)) return out;
        cx = ox + x;
        cy = oy + y;
        sx = cx;
        sy = cy;
        out.MoveTo(cx + dx, cy + dy);
        cmd = rel ? 'l' : 'L';  // further pairs are line-to
        break;
      }
      case 'L': {
        float x, y;
        if (!r.Number(x) || !r.Number(y)) return out;
        cx = ox + x;
        cy = oy + y;
        out.LineTo(cx + dx, cy + dy);
        break;
      }
      case 'H': {
        float x;
        if (!r.Number(x)) return out;
        cx = ox + x;
        out.LineTo(cx + dx, cy + dy);
        break;
      }
      case 'V': {
        float y;
        if (!r.Number(y)) return out;
        cy = oy + y;
        out.LineTo(cx + dx, cy + dy);
        break;
      }
      case 'Q': {
        float x1, y1, x, y;
        if (!r.Number(x1) || !r.Number(y1) || !r.Number(x) || !r.Number(y)) return out;
        out.QuadTo(ox + x1 + dx, oy + y1 + dy, ox + x + dx, oy + y + dy);
        cx = ox + x;
        cy = oy + y;
        break;
      }
      case 'C': {
        float x1, y1, x2, y2, x, y;
        if (!r.Number(x1) || !r.Number(y1) || !r.Number(x2) || !r.Number(y2) || !r.Number(x) || !r.Number(y))
          return out;
        out.CubicTo(ox + x1 + dx, oy + y1 + dy, ox + x2 + dx, oy + y2 + dy, ox + x + dx, oy + y + dy);
        cx = ox + x;
        cy = oy + y;
        break;
      }
      case 'A': {
        float rx, ry, rot, x, y;
        bool large, sweep;
        if (!r.Number(rx) || !r.Number(ry) || !r.Number(rot) || !r.Flag(large) || !r.Flag(sweep) || !r.Number(x) ||
            !r.Number(y))
          return out;
        cx = ox + x;
        cy = oy + y;
        out.ArcTo(rx, ry, rot, large, sweep, cx + dx, cy + dy);
        break;
      }
      case 'Z':
        out.Close();
        cx = sx;
        cy = sy;
        cmd = 0;
        break;
      default:
        return out;
    }
  }
  return out;
}

}  // namespace ui
}  // namespace lhsync
