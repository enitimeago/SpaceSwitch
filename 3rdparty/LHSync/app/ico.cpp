#include "app/ico.h"

namespace lhsync {

namespace {

void Put16(std::vector<uint8_t> &b, uint32_t v) {
  b.push_back((uint8_t)(v & 0xFF));
  b.push_back((uint8_t)((v >> 8) & 0xFF));
}

void Put32(std::vector<uint8_t> &b, uint32_t v) {
  Put16(b, v & 0xFFFF);
  Put16(b, v >> 16);
}

uint32_t Get16(const std::vector<uint8_t> &b, size_t at) { return (uint32_t)b[at] | ((uint32_t)b[at + 1] << 8); }
uint32_t Get32(const std::vector<uint8_t> &b, size_t at) { return Get16(b, at) | (Get16(b, at + 2) << 16); }

std::vector<uint8_t> Dib(const IcoImage &img) {
  const int n = img.size;
  const uint32_t mask_row = (uint32_t)((n + 31) / 32 * 4);
  std::vector<uint8_t> d;
  Put32(d, 40);                  // biSize
  Put32(d, (uint32_t)n);         // biWidth
  Put32(d, (uint32_t)(2 * n));   // biHeight: colour and mask
  Put16(d, 1);                   // biPlanes
  Put16(d, 32);                  // biBitCount
  Put32(d, 0);                   // BI_RGB
  Put32(d, (uint32_t)(n * n * 4) + mask_row * (uint32_t)n);
  Put32(d, 0);
  Put32(d, 0);
  Put32(d, 0);
  Put32(d, 0);
  for (int y = n - 1; y >= 0; y--) {  // bottom-up rows
    size_t row = (size_t)y * n * 4;
    for (int x = 0; x < n * 4; x++) d.push_back(row + x < img.bgra.size() ? img.bgra[row + x] : 0);
  }
  d.insert(d.end(), (size_t)mask_row * n, 0);
  return d;
}

}  // namespace

std::vector<uint8_t> BuildIco(const std::vector<IcoImage> &images) {
  std::vector<std::vector<uint8_t>> data;
  for (const IcoImage &img : images) data.push_back(img.png.empty() ? Dib(img) : img.png);
  std::vector<uint8_t> out;
  Put16(out, 0);
  Put16(out, 1);  // icon
  Put16(out, (uint32_t)images.size());
  uint32_t offset = 6 + 16 * (uint32_t)images.size();
  for (size_t i = 0; i < images.size(); i++) {
    int s = images[i].size;
    out.push_back((uint8_t)(s >= 256 ? 0 : s));
    out.push_back((uint8_t)(s >= 256 ? 0 : s));
    out.push_back(0);  // colour count
    out.push_back(0);
    Put16(out, 1);   // planes
    Put16(out, 32);  // bits per pixel
    Put32(out, (uint32_t)data[i].size());
    Put32(out, offset);
    offset += (uint32_t)data[i].size();
  }
  for (const auto &d : data) out.insert(out.end(), d.begin(), d.end());
  return out;
}

bool ReadIcoDirectory(const std::vector<uint8_t> &bytes, std::vector<IcoEntry> &entries) {
  if (bytes.size() < 6 || Get16(bytes, 0) != 0 || Get16(bytes, 2) != 1) return false;
  uint32_t n = Get16(bytes, 4);
  if (bytes.size() < 6 + 16 * (size_t)n) return false;
  std::vector<IcoEntry> out;
  for (uint32_t i = 0; i < n; i++) {
    size_t at = 6 + 16 * (size_t)i;
    IcoEntry e;
    e.width = bytes[at] == 0 ? 256 : bytes[at];
    e.height = bytes[at + 1] == 0 ? 256 : bytes[at + 1];
    e.bits = (int)Get16(bytes, at + 6);
    e.size = Get32(bytes, at + 8);
    e.offset = Get32(bytes, at + 12);
    if ((uint64_t)e.offset + e.size > bytes.size() || e.size < 8) return false;
    static const uint8_t kPng[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    e.png = true;
    for (int k = 0; k < 8; k++)
      if (bytes[e.offset + k] != kPng[k]) e.png = false;
    out.push_back(e);
  }
  entries = out;
  return true;
}

void UnpremultiplyBgra(std::vector<uint8_t> &bgra) {
  for (size_t i = 0; i + 3 < bgra.size(); i += 4) {
    unsigned a = bgra[i + 3];
    if (a == 0 || a == 255) continue;
    for (int k = 0; k < 3; k++) {
      unsigned v = (bgra[i + k] * 255u + a / 2) / a;
      bgra[i + k] = (uint8_t)(v > 255 ? 255 : v);
    }
  }
}

}  // namespace lhsync
