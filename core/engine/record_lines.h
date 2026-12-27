// The input lines of recording format 2 that the engine writes, without the time stamp, and
// their parsers.
#pragma once
#include <string>

#include "core/math/mat.h"
#include "core/math/quat.h"
#include "core/math/vec.h"
#include "core/engine/engine.h"
#include "core/room/station_snapshot.h"
#include "core/util/json.h"

namespace lhsync {

// The time a line's stamp "<pc_ns>" holds for t: t rounded to 1 ns, as a replay reads it back.
double StampTime(double t);

std::string PoseLine(const Quat &q, V3 p);
bool ParsePoseLine(const char *rest, Quat &q, V3 &p);

std::string BodyLine(int device, V3 raw);
bool ParseBodyLine(const char *rest, int &device, V3 &raw);

std::string ClockLine(double pc_send, double pc_recv, double headset_s);
bool ParseClockLine(const char *rest, double &pc_send, double &pc_recv, double &headset_s);

std::string StationsLine(const StationSnapshot &s);
bool ParseStationsLine(const char *rest, StationSnapshot &s);

std::string TickLine(double t);
bool ParseTickLine(const char *rest, double &t);

struct CommandLineData {
  enum Kind { Gravity, Pause, Realign, ResetRoom } kind = Realign;
  bool on = false;  // Gravity: on; Pause: paused
  M3 tilt;          // Gravity
};
std::string GravityCommandLine(bool on, const M3 &tilt);
std::string PauseCommandLine(bool paused);
std::string RealignCommandLine();
std::string ResetRoomCommandLine();
bool ParseCommandLine(const char *rest, CommandLineData &c);

// "unknown", "v1", "v2".
const char *GenerationName(Generation g);

// The "engine" object of the M record: learn_timing, arrival_clock, learn_grid, per_headset_state of c.
void WriteEngineConfig(JsonWriter &w, const Engine::Config &c);
// Sets the fields of c that the M record's "engine" object holds; false when meta has no "engine" object.
bool ReadEngineConfig(const JVal &meta, Engine::Config &c);

}  // namespace lhsync
