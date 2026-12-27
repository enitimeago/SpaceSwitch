#include "core/gravity/imu.h"

#include "core/util/json.h"

namespace lhsync {

namespace {

V3 Unit(V3 v) { return v * (1 / norm(v)); }

// A frame of a lighthouse device config, axes in the device's tracking frame: R holds the columns X Y Z, p the place.
bool Axes(const JVal *j, M3 &R, V3 &p) {
  if (!j) return false;
  const JVal *px = j->get("plus_x"), *pz = j->get("plus_z"), *pp = j->get("position");
  if (!px || !pz) return false;
  auto x = px->nums(), z = pz->nums();
  if (x.size() != 3 || z.size() != 3) return false;
  V3 X = Unit({x[0], x[1], x[2]}), Z{z[0], z[1], z[2]};
  V3 Y = Unit(cross(Z, X));
  Z = cross(X, Y);
  for (int r = 0; r < 3; r++) { R.m[r][0] = X[r]; R.m[r][1] = Y[r]; R.m[r][2] = Z[r]; }
  p = {};
  if (pp) {
    auto v = pp->nums();
    if (v.size() == 3) p = {v[0], v[1], v[2]};
  }
  return true;
}

bool Vec(const JVal *j, V3 &v) {
  if (!j) return false;
  auto n = j->nums();
  if (n.size() != 3) return false;
  v = {n[0], n[1], n[2]};
  return true;
}

}  // namespace

bool ParseImuCalibration(const std::string &config_json, ImuCalibration *out) {
  JVal root;
  M3 Rti, Rth;
  V3 pti, pth, bias, scale;
  const JVal *imu = nullptr;
  if (!JParse(config_json, root) || !(imu = root.get("imu")) || !Axes(imu, Rti, pti) ||
      !Axes(root.get("head"), Rth, pth) || !Vec(imu->get("acc_bias"), bias) || !Vec(imu->get("acc_scale"), scale))
    return false;
  out->bias = bias;
  out->scale = scale;
  out->head_imu = T(Rth) * Rti;  // head <- tracking <- IMU
  out->r_head = T(Rth) * (pti - pth);
  return true;
}

}  // namespace lhsync
