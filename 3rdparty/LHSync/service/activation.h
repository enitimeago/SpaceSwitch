// Activation: what the service does for the HMD of the host, and when it starts the app.
#pragma once
#include "service/host.h"

namespace lhsync {

enum class ActivationMode { NoHmd, LighthouseHmd, Disabled, Searching, Linked };

// "no_hmd", "lighthouse_hmd", "disabled", "searching", "linked".
const char *ActivationModeName(ActivationMode m);

class Activation {
 public:
  // hmd: Host::Hmd(), read at 2 Hz. linked: a headset part is connected and sent its hello. Returns the new mode.
  ActivationMode Update(const HmdInfo &hmd, bool enabled, bool linked);
  ActivationMode mode() const { return mode_; }

 private:
  ActivationMode mode_ = ActivationMode::NoHmd;
};

// The app start rule: the mode is linked, or searching with no remembered headset or with a remembered headset last
// used with the current streamer id.
bool ShouldStartApp(ActivationMode mode, bool any_remembered, bool remembered_with_streamer);

}  // namespace lhsync
