// The recordings folder: which recordings give way before a new one starts.
#pragma once
#include <cstddef>
#include <cstdint>
#include <vector>

namespace lhsync {

constexpr size_t kRecordingsKept = 10;             // recordings in the folder, the new one among them
constexpr uint64_t kRecordingsBytes = 8ull << 30;  // bytes. The earlier recordings hold at most this much together.

// sizes: the recordings' sizes in bytes, oldest first.
size_t RecordingsToDrop(const std::vector<uint64_t> &sizes, size_t kept = kRecordingsKept,
                        uint64_t bytes = kRecordingsBytes);

}  // namespace lhsync
