// Writer of an OpenHouse room mapping (third_party/openhouse/room_shm.h) and the script format of lhsync_fake_room.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "third_party/openhouse/room_shm.h"

namespace lhsync {
namespace fake_room {

class RoomWriter {
 public:
  RoomWriter() = default;
  ~RoomWriter();  // Close()
  RoomWriter(const RoomWriter &) = delete;
  RoomWriter &operator=(const RoomWriter &) = delete;

  // Creates the mapping, zero-filled, with room of sizeof(openhouse_room) bytes. false: *error holds the reason.
  bool Create(const std::string &name, std::string *error = nullptr);
  void Close();
  // Copies room into the mapping under the seqlock: seq odd during the copy, then even. room.seq is ignored.
  void Write(const openhouse_room &room);
  // The mapping's memory; null when closed.
  openhouse_room *room() { return room_; }

 private:
  openhouse_room *room_ = nullptr;
  void *handle_ = nullptr;  // Windows: mapping handle
  std::string name_;
};

// One base station of a script step.
struct ScriptStation {
  std::string serial;
  double p[3] = {0, 0, 0};     // m, raw lighthouse space
  double q[4] = {1, 0, 0, 0};  // w x y z
  bool visible = true, placed = true, origin = false;
  double sigma = 0.005;  // m
};

// A step: the mapping's content from time t (s after the start) on.
struct ScriptStep {
  double t = 0;
  std::vector<ScriptStation> stations;
  std::string room;
  bool beat = true;     // beat written every 0.25 s; false: beat stays at its last value
  int64_t pid = 0;      // 0: the writer's own pid
  int settled = 0;      // the mapping's settled field
  uint64_t epoch = 0;   // the mapping's epoch field
  uint32_t magic = OPENHOUSE_ROOM_MAGIC;
  uint32_t version = OPENHOUSE_ROOM_VERSION;
};

struct Script {
  std::vector<ScriptStep> steps;  // in time order
  double end = 0;                 // s after the start; the mapping is removed then
};

// Script JSON: {"end": s, "steps".
bool ParseScript(const std::string &json, Script *out, std::string *error);

// The mapping content of step s with the given beat (s) and pid.
openhouse_room RoomOf(const ScriptStep &s, double beat, int64_t pid);

}  // namespace fake_room
}  // namespace lhsync
