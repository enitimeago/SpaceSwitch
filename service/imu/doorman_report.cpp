#include "service/imu/doorman_report.h"

namespace lhsync {

namespace {

constexpr uint8_t kItems = 0x80;
constexpr uint8_t kFragment = 0x81;
constexpr uint8_t kPacked = 0x82;
constexpr uint8_t kNoItemStarts = 0xFF;

int16_t I16(const uint8_t *p) { return (int16_t)(uint16_t)(p[0] | (p[1] << 8)); }

uint32_t U32(const uint8_t *p) {
  return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

}  // namespace

DoormanParser::DoormanParser() { Reset(); }

void DoormanParser::Reset() {
  for (int s = 0; s < kDoormanSlots; s++) {
    frag_[s].clear();
    pack_[s].clear();
    pack_seq_[s] = -1;
  }
}

void DoormanParser::Feed(const uint8_t *r, size_t n, const FrameFn &frame) {
  if (!r || n < 3) return;
  if (r[0] == kPacked) {
    FeedPacked(r, n, frame);
    return;
  }
  if (r[0] != kItems && r[0] != kFragment) return;
  int slot = r[1];
  if (slot >= kDoormanSlots) return;
  size_t len = r[2];
  if (len > n - 3) len = n - 3;
  if (r[0] == kFragment)
    FeedFragment(r + 3, len, slot, frame);
  else
    FeedItems(r + 3, len, slot, frame);
}

void DoormanParser::FeedItems(const uint8_t *body, size_t len, int slot, const FrameFn &frame) {
  frag_[slot].clear();
  size_t i = 0;
  while (i < len) {
    size_t fl = body[i];
    if (fl == 0 || i + 1 + fl > len) break;
    frame(slot, body + i + 1, fl);
    i += 1 + fl;
  }
}

void DoormanParser::FeedFragment(const uint8_t *body, size_t len, int slot, const FrameFn &frame) {
  std::vector<uint8_t> &b = frag_[slot];
  b.insert(b.end(), body, body + len);
  if (b.empty()) return;
  size_t fl = b[0];
  if (fl == 0) {
    b.clear();
    return;
  }
  if (b.size() < 1 + fl) return;
  frame(slot, b.data() + 1, fl);
  b.clear();
}

void DoormanParser::FeedPacked(const uint8_t *r, size_t n, const FrameFn &frame) {
  if (n < 5) return;
  int slot = r[1];
  if (slot >= kDoormanSlots) return;
  size_t len = r[2];
  if (len > n - 5) len = n - 5;
  int seq = r[3];
  size_t first = r[4];
  std::vector<uint8_t> &b = pack_[slot];
  size_t from = 0;
  if (pack_seq_[slot] != seq) {
    b.clear();
    if (first == kNoItemStarts || first > len) {
      pack_seq_[slot] = -1;
      return;
    }
    from = first;
  }
  pack_seq_[slot] = (seq + 1) & 0xFF;
  const uint8_t *body = r + 5;
  b.insert(b.end(), body + from, body + len);
  size_t i = 0;
  while (i < b.size()) {
    size_t fl = b[i];
    if (fl == 0) {
      b.clear();
      pack_seq_[slot] = -1;
      return;
    }
    if (i + 1 + fl > b.size()) break;
    frame(slot, b.data() + i + 1, fl);
    i += 1 + fl;
  }
  b.erase(b.begin(), b.begin() + (std::ptrdiff_t)i);
}

bool DecodeDoormanImu(const uint8_t *f, size_t n, double arrival, ImuSample *out) {
  if (!f || !out || n != 18 || f[0] != 'p') return false;
  const uint8_t *s = f + 1;
  out->arrival = arrival;
  for (int i = 0; i < 3; i++) {
    out->acc[i] = I16(s + 2 * i);
    out->gyro[i] = I16(s + 6 + 2 * i);
  }
  out->tick = U32(s + 12);
  return true;
}

}  // namespace lhsync
