#include "app/preview.h"

#include <cstdio>
#include <filesystem>
#include <memory>
#include <system_error>

#include "app/pages/page_app.h"
#include "app/pages/samples.h"
#include "core/util/strings.h"
#include "ui/offscreen.h"
#include "ui/theme.h"

namespace lhsync {

int RenderPreview(const std::string &folder, const std::string &app_version) {
  std::error_code ec;
  std::filesystem::create_directories(std::filesystem::u8path(folder), ec);
  if (ec) {
    std::fprintf(stderr, "preview: cannot create %s: %s\n", folder.c_str(), ec.message().c_str());
    return -1;
  }
  const int w = (int)ui::theme::kPageWidth, h = (int)ui::theme::kPageHeight;
  std::unique_ptr<ui::OffscreenTarget> target = ui::CreateOffscreenTarget(w, h, 1.0f);
  if (!target) {
    std::fprintf(stderr, "preview: no drawing target\n");
    return -1;
  }
  int written = 0, failed = 0;
  for (pages::Sample &s : pages::PreviewSamples(app_version)) {
    pages::PageApp app;
    app.ui = s.ui;
    app.page_h = (float)h;
    ui::Canvas &cv = target->Begin();
    app.Draw(cv, s.model, 0.0);
    bool ok = target->End();
    std::string path = JoinPath(folder, s.name + ".png");
    if (!ok || !target->SavePng(path)) {
      std::fprintf(stderr, "preview: %s failed\n", path.c_str());
      failed++;
      continue;
    }
    std::printf("%s\n", path.c_str());
    written++;
  }
  std::printf("preview: %d files, %d failed\n", written, failed);
  return failed ? -1 : written;
}

}  // namespace lhsync
