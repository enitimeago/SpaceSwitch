// openhouse_room: the base stations of the OpenHouse room mapping (third_party/openhouse/room_shm.h, version 1).
#include "service/stations/openhouse_room.h"

#include <atomic>
#include <cmath>
#include <cstring>
#include <thread>

#include "platform/process.h"
#include "platform/shared_memory.h"
#include "service/stations/station_source.h"

namespace lhsync {

static_assert(sizeof(openhouse_room_base) == 112, "openhouse_room_base layout");
static_assert(sizeof(openhouse_room) == 1896, "openhouse_room layout");
static_assert(offsetof(openhouse_room, seq) == 8, "openhouse_room seq offset");

namespace {

uint32_t LoadSeq(const openhouse_room *r) {
  uint32_t s = *reinterpret_cast<const volatile uint32_t *>(&r->seq);
  std::atomic_thread_fence(std::memory_order_acquire);
  return s;
}

std::string Text(const char *p, size_t max) {
  size_t n = 0;
  while (n < max && p[n]) n++;
  return std::string(p, n);
}

bool Finite(const double *v, int n) {
  for (int i = 0; i < n; i++)
    if (!std::isfinite(v[i])) return false;
  return true;
}

class OpenHouseRoomSource : public StationSource {
 public:
  explicit OpenHouseRoomSource(std::string name) : name_(std::move(name)) {}
  const char *name() const override { return "openhouse"; }

  bool Read(double now, StationSnapshot &out) override {
    if (!shm_.is_open() && !shm_.Open(name_)) return false;
    openhouse_room room;
    if (!ReadRoomSeqlock(shm_.data(), shm_.size(), &room) || room.magic != OPENHOUSE_ROOM_MAGIC ||
        room.version != OPENHOUSE_ROOM_VERSION || room.beat == 0 || !(now - room.beat < kRoomBeatS) ||
        !platform::ProcessAlive(room.pid)) {
      shm_.Close();  // the next Read opens the mapping again
      return false;
    }
    tracker_.Update(now, room, out);
    return true;
  }

 private:
  std::string name_;
  platform::SharedMemoryReader shm_;
  RoomTracker tracker_;
};

}  // namespace

bool ReadRoomSeqlock(const void *mem, size_t size, openhouse_room *out, int max_tries,
                     const std::function<void(int)> &between) {
  if (!mem || size < sizeof(openhouse_room)) return false;
  const auto *r = static_cast<const openhouse_room *>(mem);
  for (int k = 1; k <= max_tries; k++) {
    uint32_t s0 = LoadSeq(r);
    if (!(s0 & 1u)) {
      std::memcpy(out, (const void *)r, sizeof(openhouse_room));
      std::atomic_thread_fence(std::memory_order_acquire);
      if (LoadSeq(r) == s0) return true;
    }
    if (between) between(k);
    else std::this_thread::yield();
  }
  return false;
}

void RoomTracker::Update(double now, const openhouse_room &room, StationSnapshot &out) {
  std::string id = Text(room.room, sizeof room.room);
  if (first_ || id != room_) {
    place_.clear();
    room_ = id;
    room_epoch_ = room.epoch;
    last_move_ = now;
    first_ = false;
  }
  out = StationSnapshot();
  out.origin = StationOrigin::OpenHouse;
  out.held = true;
  out.room = id;
  bool moved = false;
  int count = room.count < 0 ? 0 : room.count > OPENHOUSE_ROOM_MAX_BASES ? OPENHOUSE_ROOM_MAX_BASES : room.count;
  for (int i = 0; i < count; i++) {
    const openhouse_room_base &b = room.bases[i];
    if (!b.visible) continue;
    if (!b.placed || !(b.sigma <= kRoomMaxSigmaM)) {
      out.placing++;
      continue;
    }
    if (!Finite(b.p, 3) || !Finite(b.q, 4)) continue;
    Quat q{b.q[0], b.q[1], b.q[2], b.q[3]};
    double qn = std::sqrt(q.w * q.w + q.x * q.x + q.y * q.y + q.z * q.z);
    if (!(qn > 1e-9)) continue;
    q = {q.w / qn, q.x / qn, q.y / qn, q.z / qn};
    StationPose s;
    s.serial = Text(b.serial, sizeof b.serial);
    s.p = {b.p[0], b.p[1], b.p[2]};
    s.R = ToM3(q);
    auto it = place_.find(s.serial);
    if (it == place_.end()) {
      place_[s.serial] = {s.p, q};
    } else if (norm(s.p - it->second.p) > kRoomMoveM || QuatDeg(it->second.q, q) > kRoomTurnDeg) {
      it->second = {s.p, q};
      moved = true;
    }
    out.stations.push_back(s);
  }
  if (moved) last_move_ = now;
  if (moved || room.epoch != room_epoch_) epoch_++;
  room_epoch_ = room.epoch;
  out.epoch = epoch_;
  out.settled = room.settled != 0 && (int)out.stations.size() >= kRoomSettleStations && now - last_move_ >= kRoomSettleS;
}

std::unique_ptr<StationSource> MakeOpenHouseRoomSource(const std::string &mapping_name) {
  return std::make_unique<OpenHouseRoomSource>(mapping_name.empty() ? platform::OpenHouseRoomMappingName()
                                                                    : mapping_name);
}

}  // namespace lhsync
