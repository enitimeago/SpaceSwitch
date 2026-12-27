#include "service/activation.h"

namespace lhsync {

const char *ActivationModeName(ActivationMode m) {
  switch (m) {
    case ActivationMode::LighthouseHmd: return "lighthouse_hmd";
    case ActivationMode::Disabled: return "disabled";
    case ActivationMode::Searching: return "searching";
    case ActivationMode::Linked: return "linked";
    default: return "no_hmd";
  }
}

ActivationMode Activation::Update(const HmdInfo &hmd, bool enabled, bool linked) {
  if (mode_ == ActivationMode::LighthouseHmd) return mode_;
  if (!hmd.present) {
    mode_ = ActivationMode::NoHmd;
  } else if (hmd.lighthouse_tracked) {
    mode_ = ActivationMode::LighthouseHmd;
  } else if (!enabled) {
    mode_ = ActivationMode::Disabled;
  } else {
    mode_ = linked ? ActivationMode::Linked : ActivationMode::Searching;
  }
  return mode_;
}

bool ShouldStartApp(ActivationMode mode, bool any_remembered, bool remembered_with_streamer) {
  if (mode == ActivationMode::Linked) return true;
  if (mode == ActivationMode::Searching) return !any_remembered || remembered_with_streamer;
  return false;
}

}  // namespace lhsync
