// Head sample source: the streamer's own head poses at their time on the headset's clock.
#pragma once
#include "core/math/quat.h"
#include "core/math/vec.h"

namespace lhsync {

struct HeadSample {
  double headset_s = 0;  // s, the headset's CLOCK_MONOTONIC
  Quat q;                // headset space
  V3 p;                  // m
};

class HeadSampleSource {
 public:
  virtual ~HeadSampleSource() = default;
  // The samples since the last call, oldest first, at most max.
  virtual int Read(HeadSample *out, int max) = 0;
};

}  // namespace lhsync
