// The base stations at one moment, from one source: a station source (service/stations/station_source.h) or the host's
// own list (Host::Stations).
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "core/room/station.h"

namespace lhsync {

// Where a station list comes from.
enum class StationOrigin { Runtime, OpenHouse, Other };

// "runtime", "openhouse", "other".
inline const char *StationOriginName(StationOrigin o) {
  switch (o) {
    case StationOrigin::OpenHouse: return "openhouse";
    case StationOrigin::Other: return "other";
    default: return "runtime";
  }
}

// StationPose::serial holds the serial number as a source or a host gives it.
struct StationSnapshot {
  std::vector<StationPose> stations;  // placed stations only; raw lighthouse space
  StationOrigin origin = StationOrigin::Runtime;
  bool held = false;    // the lighthouse driver keeps this room fixed
  bool settled = true;  // false: the stations are still being placed
  int placing = 0;      // stations seen but not placed well enough yet; not recorded
  uint64_t epoch = 0;   // changes when stations moved
  bool level = false;   // the source measured which way is down (Valve's driver does)
  std::string room;     // room id; "" when the source has none
};

}  // namespace lhsync
