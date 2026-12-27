// Base stations: pose, channel, generation, rotor period.
#pragma once
#include <string>

#include "core/math/mat.h"
#include "core/math/vec.h"

#include "core/room/constants.h"

namespace lhsync {


enum class Generation { Unknown, V1, V2 };

struct StationPose {
  std::string serial;
  V3 p;  // m
  M3 R;  // station axes; R.col(2) is the direction the station faces
  int channel = 0;  // 1..16 for 2.0 stations; 0 when unknown
  Generation generation = Generation::Unknown;
};

// s, rotor period of a 2.0 station on channel 1..16 (ticks of 48 MHz); 0 for any other channel.
inline double RotorPeriod(int channel) {
  static const int kRotorTicks[16] = {959000, 957000, 953000, 949000, 947000, 943000, 941000, 939000,
                                      937000, 929000, 919000, 911000, 907000, 901000, 893000, 887000};
  return channel >= 1 && channel <= 16 ? kRotorTicks[channel - 1] / 48e6 : 0;
}

}  // namespace lhsync
