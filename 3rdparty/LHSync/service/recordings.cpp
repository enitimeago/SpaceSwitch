#include "service/recordings.h"

namespace lhsync {

size_t RecordingsToDrop(const std::vector<uint64_t> &sizes, size_t kept, uint64_t bytes) {
  uint64_t total = 0;
  for (uint64_t s : sizes) total += s;
  size_t drop = 0;
  for (size_t left = sizes.size(); left > 0 && (left >= kept || (left > 1 && total > bytes)); left--) {
    total -= sizes[drop];
    drop++;
  }
  return drop;
}

}  // namespace lhsync
