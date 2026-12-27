// Windows icon files (.ico): writer and reader of the image directory.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace lhsync {

// Sizes of the app icon file, px.
constexpr int kIcoSizes[] = {16, 20, 24, 32, 40, 48, 64, 256};

struct IcoImage {
  int size = 0;                 // width and height, px (1 to 256)
  std::vector<uint8_t> bgra;    // size * size pixels, rows top to bottom, B G R A, straight alpha; used when png is empty
  std::vector<uint8_t> png;     // PNG file bytes; stored as they are
};

// The icon file of the images in the given order: 32-bit DIB entries with an empty AND mask, or PNG entries.
std::vector<uint8_t> BuildIco(const std::vector<IcoImage> &images);

struct IcoEntry {
  int width = 0, height = 0, bits = 0;
  bool png = false;
  uint32_t size = 0, offset = 0;
};
// The directory of an icon file. false when the bytes are no icon file or an entry points outside them.
bool ReadIcoDirectory(const std::vector<uint8_t> &bytes, std::vector<IcoEntry> &entries);

// Premultiplied alpha to straight alpha, in place (B G R A).
void UnpremultiplyBgra(std::vector<uint8_t> &bgra);

// Draws the app icon at every size of kIcoSizes and writes the icon file (Windows; Direct2D and WIC).
bool WriteAppIconFile(const std::string &path, std::string *error);

}  // namespace lhsync
