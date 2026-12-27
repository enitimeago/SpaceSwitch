// --preview: every sample page (app/pages/samples.h) rendered to <folder>/<name>.png at 1280 x 800.
#pragma once
#include <string>

namespace lhsync {

// Returns the number of files written; -1 when the folder or the drawing target cannot be created, or a page
// fails.
int RenderPreview(const std::string &folder, const std::string &app_version);

}  // namespace lhsync
