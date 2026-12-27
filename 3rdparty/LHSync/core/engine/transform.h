// Transform from raw lighthouse space to headset space.
#pragma once
#include "core/math/quat.h"
#include "core/math/vec.h"

namespace lhsync {

// p_headset = q * p_raw + t.
struct Transform {
  bool active = false;  // false: there is no alignment to apply
  Quat q;
  V3 t;  // m
};

}  // namespace lhsync
