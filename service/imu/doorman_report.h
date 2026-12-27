// Input reports of Doorman dongles (USB 6767:0727): the frames of each slot and the IMU samples they carry.
#pragma once
#include <cstddef>
#include <cstdint>
#include <functional>
#include <vector>

#include "core/gravity/imu.h"

namespace lhsync {

// 10: slots of a dongle.
constexpr int kDoormanSlots = 10;

// The frame reassembly state of one dongle, all its interfaces together. Not thread-safe.
class DoormanParser {
 public:
  // f: the frame's n bytes (n >= 1), valid during the call.
  using FrameFn = std::function<void(int slot, const uint8_t *f, size_t n)>;

  DoormanParser();
  // One report r of n bytes, type byte first. Calls frame for each frame it completes, in order.
  void Feed(const uint8_t *r, size_t n, const FrameFn &frame);
  // Drops every unfinished frame.
  void Reset();

 private:
  void FeedItems(const uint8_t *body, size_t len, int slot, const FrameFn &frame);
  void FeedFragment(const uint8_t *body, size_t len, int slot, const FrameFn &frame);
  void FeedPacked(const uint8_t *r, size_t n, const FrameFn &frame);

  std::vector<uint8_t> frag_[kDoormanSlots];  // 0x81: bytes of the unfinished [len][frame]
  std::vector<uint8_t> pack_[kDoormanSlots];  // 0x82: bytes of the unfinished item
  int pack_seq_[kDoormanSlots];               // 0x82: the next seq expected; -1 waits for a restart
};

// The IMU sample of frame f (n bytes) with arrival time arrival. false unless n is 18 and f[0] is 'p'.
bool DecodeDoormanImu(const uint8_t *f, size_t n, double arrival, ImuSample *out);

}  // namespace lhsync
