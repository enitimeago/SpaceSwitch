// Alignment: yaw and translation from the reference frame to headset space.
#pragma once
#include "core/math/vec.h"

namespace lhsync {

struct Alignment {
  double yaw = 0;  // rad, about +y
  V3 t;            // m
  // 0: yaw, 1..3: t.x, t.y, t.z.
  double &operator[](int i) { return i == 0 ? yaw : t[i - 1]; }
  double operator[](int i) const { return i == 0 ? yaw : t[i - 1]; }
};

}  // namespace lhsync
