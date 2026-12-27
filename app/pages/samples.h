// Built-in page models for --preview and the tests. Headset model names come from the built-in modules at run time.
#pragma once
#include <string>
#include <vector>

#include "app/pages/model.h"
#include "app/pages/page_app.h"

namespace lhsync {
namespace pages {

struct Sample {
  std::string name;  // file name stem: <tab>_<state>
  PageModel model;
  UiState ui;
};

// Status message text for a state value (and "acquiring_still", "acquiring_frozen"), with
// the given headset model name and warnings.
std::string SampleStatusJson(const std::string &state, const std::string &model_name,
                             const std::vector<std::string> &warnings);

// Page model of a state; "not_responding" gives the aligned status with not_responding set.
PageModel SampleModel(const std::string &state, const std::string &app_version);

// The preview set: every tab in every state, each message bar, the Reset room dialog, the Headset expander open, the
// controller relay row, the Modules tab states.
std::vector<Sample> PreviewSamples(const std::string &app_version);

// The states the preview renders, in order.
const std::vector<std::string> &SampleStates();

}  // namespace pages
}  // namespace lhsync
