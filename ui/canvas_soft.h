// Software targets (Linux): PlutoVG on a pixel buffer of 4 bytes per pixel, B G R A, alpha premultiplied, rows top to
// bottom.
#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "ui/canvas.h"

namespace lhsync {
namespace ui {

// Font folders in search order: $LHSYNC_FONT_DIR.
std::vector<std::string> FontDirs();

// Font files found in the folders (searched recursively, .ttf and .otf).
struct FontFiles {
  std::string family;    // "Liberation Sans", "DejaVu Sans", "Noto Sans"; empty when none was found
  std::string regular;   // path of the regular face
  std::string semibold;  // path of the face of weight 600
  std::string error;     // reason when family is empty
};
FontFiles FindFontFiles(const std::vector<std::string> &dirs);

// Loaded faces, shared by the targets of a process.
class SoftFonts {
 public:
  explicit SoftFonts(const FontFiles &files);
  ~SoftFonts();
  SoftFonts(const SoftFonts &) = delete;
  SoftFonts &operator=(const SoftFonts &) = delete;

  bool ok() const { return regular_ != nullptr; }
  const FontFiles &files() const { return files_; }
  // The error text of a missing face; empty when ok().
  const std::string &error() const { return error_; }
  // Opaque plutovg_font_face_t of a type; nullptr without a font.
  void *Face(Type t) const;
  // Advance width in page units; without a font 0.5 x the type size per code point.
  float Measure(const std::string &s, Type t) const;

 private:
  FontFiles files_;
  std::string error_;
  void *regular_ = nullptr;
  void *semibold_ = nullptr;
};

// The faces of FindFontFiles(FontDirs()), loaded at the first call.
std::shared_ptr<SoftFonts> DefaultFonts();

// Drawing target of a pixel buffer. Page units map to pixels by the scale given to Begin.
class SoftTarget {
 public:
  virtual ~SoftTarget() = default;
  // Pixel size; the content is cleared.
  virtual void Resize(int width, int height) = 0;
  virtual Canvas &Begin(float scale) = 0;
  virtual bool End() = 0;
  virtual int Width() const = 0;
  virtual int Height() const = 0;
  // Width() x Height() pixels, B G R A, alpha premultiplied, stride Width() x 4 bytes.
  virtual const uint8_t *Data() const = 0;
  virtual bool SavePng(const std::string &path) const = 0;
};

// fonts: nullptr selects DefaultFonts(). nullptr when the buffer cannot be created.
std::unique_ptr<SoftTarget> CreateSoftTarget(int width, int height, std::shared_ptr<SoftFonts> fonts = nullptr);



}  // namespace ui
}  // namespace lhsync
