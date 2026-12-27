// OpenHouse room mapping: seqlock read and the epoch and settled rules of the openhouse_room source.
#pragma once
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <string>

#include "core/math/quat.h"
#include "core/room/station_snapshot.h"
#include "third_party/openhouse/room_shm.h"

namespace lhsync {

// 0.01 m: a used station that moved further than this from its last place raises the epoch.
constexpr double kRoomMoveM = 0.01;
// 0.3 deg: a used station that turned further than this from its last orientation raises the epoch.
constexpr double kRoomTurnDeg = 0.3;
// 3 s: time without a move before the room is settled.
constexpr double kRoomSettleS = 3.0;
// 2: stations needed for a settled room.
constexpr int kRoomSettleStations = 2;
// 0.025 m: largest position uncertainty (sigma) of a used station.
constexpr double kRoomMaxSigmaM = 0.025;
// 2 s: largest age of the mapping's beat.
constexpr double kRoomBeatS = 2.0;
// 64: reads of a mapping whose seq is odd or changed before the read gives up.
constexpr int kRoomReadTries = 64;

// Copies the room out of mem (size bytes) under the seqlock in seq: seq even and unchanged across the copy.
bool ReadRoomSeqlock(const void *mem, size_t size, openhouse_room *out, int max_tries = kRoomReadTries,
                     const std::function<void(int)> &between = nullptr);

// The used stations, epoch and settled flag of successive room copies. now: s.
class RoomTracker {
 public:
  // Fills out (stations, origin OpenHouse, held, settled, epoch, room) from a consistent copy taken at now.
  // settled: the room's own settled flag and this tracker's rule. epoch: raised by a move or a new room epoch.
  void Update(double now, const openhouse_room &room, StationSnapshot &out);

 private:
  struct Place {
    V3 p;
    Quat q;
  };
  std::map<std::string, Place> place_;  // per serial: the place at the last move or at first sight
  std::string room_;
  uint64_t room_epoch_ = 0;  // the room's epoch at the last Update
  bool first_ = true;
  double last_move_ = 0;
  uint64_t epoch_ = 0;
};

}  // namespace lhsync
