// Offscreen drawing target: a bitmap in memory, saved as PNG. Windows: Direct2D on a WIC bitmap.
#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "ui/canvas.h"

namespace lhsync {
namespace ui {

class OffscreenTarget {
 public:
  virtual ~OffscreenTarget() = default;
  // Canvas for one frame; valid between Begin and End.
  virtual Canvas &Begin() = 0;
  virtual bool End() = 0;
  // PNG of the last frame. path is UTF-8.
  virtual bool SavePng(const std::string &path) = 0;
  // Pixels of the last frame: rows top to bottom, 4 bytes per pixel, B G R A, alpha premultiplied.
  virtual bool Pixels(std::vector<uint8_t> &bgra) = 0;
  virtual int Width() const = 0;
  virtual int Height() const = 0;
};

// Bitmap of width x height pixels; the canvas maps one page unit to scale pixels. nullptr on failure.
std::unique_ptr<OffscreenTarget> CreateOffscreenTarget(int width, int height, float scale);

}  // namespace ui
}  // namespace lhsync
