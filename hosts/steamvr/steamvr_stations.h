// SteamVrStations: the base stations' raw poses as the tap stores them and as GetRawTrackedDevicePoses
// supplies them when the tap is installed.
#pragma once
#include <cstdint>

#include "core/math/quat.h"
#include "core/math/vec.h"
#include "core/room/station_snapshot.h"
#include "hosts/steamvr/devices.h"
#include "hosts/steamvr/seq_buffer.h"
#include "hosts/steamvr/openvr_sdk.h"

namespace lhsync {

// true: q has a norm within 0.05 of 1 (squared norm 0.9 to 1.1) and p and q are finite.
bool PlausiblePose(V3 p, const Quat &q);

class SteamVrStations {
 public:
  // A station pose in raw lighthouse space. Pose threads; one writer per index.
  void Store(uint32_t index, V3 p, const Quat &q);
  // The poses of GetRawTrackedDevicePoses: the valid, connected, Running_OK, plausible ones are stored.
  void StoreRaw(const vr::TrackedDevicePose_t *poses, uint32_t count);
  // The stored poses of the devices of kind Station: origin Runtime, held false, settled true, epoch 0, room "".
  bool Snapshot(const Devices &devices, StationSnapshot &out) const;

 private:
  SeqBuffer<7> pose_[Devices::kMax];  // p x y z, q w x y z
};

}  // namespace lhsync
