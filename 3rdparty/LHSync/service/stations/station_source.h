// Station source: a place the base stations' poses come from, other than the host's own list.
#pragma once
#include <memory>
#include <string>

#include "core/room/station_snapshot.h"

namespace lhsync {

class StationSource {
 public:
  virtual ~StationSource() = default;
  // The source name in status and events: "openhouse", or the name of a local source (hosts/steamvr/local_sources.h).
  virtual const char *name() const = 0;
  // false: the source is absent now. now: s, service clock. Called on the worker thread.
  virtual bool Read(double now, StationSnapshot &out) = 0;
};

// The OpenHouse room mapping (Local\openhouse-room on Windows, /openhouse-room-<uid> on Linux).
std::unique_ptr<StationSource> MakeOpenHouseRoomSource(const std::string &mapping_name = "");

}  // namespace lhsync
