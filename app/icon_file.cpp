// --write-icon (Windows): the app icon drawn with Direct2D at every size of kIcoSizes.
#include <cstdio>
#include <filesystem>
#include <memory>
#include <system_error>

#include "app/ico.h"
#include "core/util/files.h"
#include "ui/icons.h"
#include "ui/offscreen.h"

namespace lhsync {

bool WriteAppIconFile(const std::string &path, std::string *error) {
  std::vector<IcoImage> images;
  for (int size : kIcoSizes) {
    std::unique_ptr<ui::OffscreenTarget> t = ui::CreateOffscreenTarget(size, size, 1.0f);
    if (!t) {
      if (error) *error = "no drawing target";
      return false;
    }
    ui::Canvas &cv = t->Begin();
    cv.Clear(ui::Rgb(0, 0));
    ui::DrawAppIcon(cv, 0, 0, (float)size);
    IcoImage img;
    img.size = size;
    if (!t->End()) {
      if (error) *error = "drawing failed";
      return false;
    }
    if (size >= 256) {
      std::string tmp = path + ".png.tmp";
      std::string bytes;
      bool ok = t->SavePng(tmp) && ReadFile(tmp, bytes);
      std::error_code ec;
      std::filesystem::remove(std::filesystem::u8path(tmp), ec);
      if (!ok) {
        if (error) *error = "PNG encoding failed";
        return false;
      }
      img.png.assign(bytes.begin(), bytes.end());
    } else {
      if (!t->Pixels(img.bgra)) {
        if (error) *error = "pixels unreadable";
        return false;
      }
      UnpremultiplyBgra(img.bgra);
    }
    images.push_back(img);
  }
  std::vector<uint8_t> ico = BuildIco(images);
  std::FILE *f = std::fopen(path.c_str(), "wb");
  if (!f) {
    if (error) *error = "cannot write " + path;
    return false;
  }
  bool ok = std::fwrite(ico.data(), 1, ico.size(), f) == ico.size();
  ok = std::fclose(f) == 0 && ok;
  if (!ok && error) *error = "cannot write " + path;
  return ok;
}

}  // namespace lhsync
