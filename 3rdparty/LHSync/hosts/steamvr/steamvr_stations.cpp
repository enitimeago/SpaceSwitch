#include "hosts/steamvr/steamvr_stations.h"

#include <cmath>

namespace lhsync {

bool PlausiblePose(V3 p, const Quat &q) {
  double qq = q.w * q.w + q.x * q.x + q.y * q.y + q.z * q.z;
  return std::isfinite(p.x + p.y + p.z) && std::isfinite(qq) && qq > 0.9 && qq < 1.1;
}

void SteamVrStations::Store(uint32_t index, V3 p, const Quat &q) {
  if (index >= Devices::kMax) return;
  const double v[7] = {p.x, p.y, p.z, q.w, q.x, q.y, q.z};
  pose_[index].Write(v);
}

void SteamVrStations::StoreRaw(const vr::TrackedDevicePose_t *poses, uint32_t count) {
  for (uint32_t i = 0; i < count && i < Devices::kMax; i++) {
    const vr::TrackedDevicePose_t &tp = poses[i];
    if (!tp.bPoseIsValid || !tp.bDeviceIsConnected || tp.eTrackingResult != vr::TrackingResult_Running_OK) continue;
    const auto &m = tp.mDeviceToAbsoluteTracking.m;
    M3 R;
    for (int r = 0; r < 3; r++)
      for (int c = 0; c < 3; c++) R.m[r][c] = m[r][c];
    double det = R.m[0][0] * (R.m[1][1] * R.m[2][2] - R.m[1][2] * R.m[2][1]) -
                 R.m[0][1] * (R.m[1][0] * R.m[2][2] - R.m[1][2] * R.m[2][0]) +
                 R.m[0][2] * (R.m[1][0] * R.m[2][1] - R.m[1][1] * R.m[2][0]);
    if (!std::isfinite(det) || std::fabs(det - 1) > 0.1) continue;
    V3 p{m[0][3], m[1][3], m[2][3]};
    Quat q = ToQuat(R);
    if (!PlausiblePose(p, q)) continue;
    Store(i, p, q);
  }
}

bool SteamVrStations::Snapshot(const Devices &devices, StationSnapshot &out) const {
  out = StationSnapshot();
  out.origin = StationOrigin::Runtime;
  out.held = false;
  out.settled = true;
  out.epoch = 0;
  out.room.clear();
  for (uint32_t i = 0; i < Devices::kMax; i++) {
    if (devices.kind(i) != DeviceKind::Station) continue;
    double v[7];
    if (!pose_[i].Read(v)) continue;
    StationPose s;
    s.serial = devices.info(i).serial;
    s.p = V3{v[0], v[1], v[2]};
    s.R = ToM3(Quat{v[3], v[4], v[5], v[6]});
    s.generation = devices.generation(i);
    s.channel = s.generation == Generation::V2 ? devices.channel(i) : 0;
    out.stations.push_back(s);
  }
  return !out.stations.empty();
}

}  // namespace lhsync
