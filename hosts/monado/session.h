// The end of one VR session: LHSync quits once the runtime it served is gone.
#pragma once

namespace lhsync {
namespace monado {

// Longer than a runtime takes to start over.
constexpr double kGoneS = 30;

// When the runtime has been gone for kGoneS.
class SessionEnd {
 public:
  bool Over(double now, bool connected) {
    if (connected || since_ < 0) since_ = now;
    return now - since_ >= kGoneS;
  }

 private:
  double since_ = -1;
};

}  // namespace monado
}  // namespace lhsync
