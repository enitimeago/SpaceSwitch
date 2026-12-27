// Sightings as the solver keeps them, and the head-and-direction cells that weigh them.
#pragma once
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <vector>

#include "core/math/vec.h"

namespace lhsync {

inline const double kInf = std::numeric_limits<double>::infinity();

// Sightings in headset space, one entry per index.
struct Rays {
  std::vector<double> T, G;  // pose time (s, service clock); frame time on the headset's clock (s, NaN unknown)
  std::vector<V3> O, D;      // ray origin (m) and unit direction
  std::vector<int> C;        // camera
  std::vector<char> B;       // 1: peak >= kBright
  std::vector<float> A;      // solid angle of the blob (sr)
  size_t size() const { return T.size(); }
};

struct CellKey {
  int64_t k[6];
  bool operator==(const CellKey &o) const { return !memcmp(k, o.k, sizeof k); }
};

// FNV-1a of the six cell indices.
struct CellHash {
  size_t operator()(const CellKey &c) const {
    uint64_t h = 1469598103934665603ull;
    for (int i = 0; i < 6; i++) { h ^= (uint64_t)c.k[i]; h *= 1099511628211ull; }
    return (size_t)h;
  }
};

// The cell of a sighting: head position in 0.05 m steps, direction in steps of 1/30 per component (about 2 deg);
// rounding half to even (nearbyint).
inline CellKey KeyOf(V3 o, V3 d) {
  return {{(int64_t)std::nearbyint(o.x / 0.05), (int64_t)std::nearbyint(o.y / 0.05), (int64_t)std::nearbyint(o.z / 0.05),
           (int64_t)std::nearbyint(d.x * 30), (int64_t)std::nearbyint(d.y * 30), (int64_t)std::nearbyint(d.z * 30)}};
}

}  // namespace lhsync
