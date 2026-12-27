#include "core/rig/camera_list.h"

#include <cmath>
#include <cstdlib>
#include <vector>

namespace lhsync {

namespace {
constexpr double kIrScale = 1 / 1.00434;  // OV7251 sensors
}  // namespace

bool ParseCameraList(const JVal &cams, CameraRig &rig, std::string *error) {
  rig = CameraRig();
  int n = 0;
  for (auto &c : cams.a) {
    const JVal *id = c.get("Id"), *size = c.get("ImageSize"), *dfc = c.get("DeviceFromCamera");
    const JVal *proj = c.get("Projection"), *dist = c.get("Distortion"), *shutter = c.get("Shutter");
    const JVal *sensor = c.get("SensorType");
    if (!id || !size || !dfc || !proj || !dist) continue;
    int i = id->t == JVal::Str ? atoi(id->s.c_str()) : (int)id->num(-1);
    if (i < 0 || i >= kMaxCam) continue;
    const JVal *type = shutter ? shutter->get("Type") : nullptr;
    if (type && type->t == JVal::Str && type->s == "Rolling") continue;
    auto sz = size->nums(), T = dfc->nums();
    auto pc = proj->get("Coefficients") ? proj->get("Coefficients")->nums() : std::vector<double>();
    auto dc = dist->get("Coefficients") ? dist->get("Coefficients")->nums() : std::vector<double>();
    if (sz.size() < 2 || T.size() < 16 || pc.size() < 3 || dc.size() < 8) continue;
    RigCamera k;
    k.w = (int)sz[0];
    k.h = (int)sz[1];
    for (int r = 0; r < 3; r++)
      for (int q = 0; q < 3; q++) k.R.m[r][q] = T[r * 4 + q];
    k.t = {T[3], T[7], T[11]};
    k.lens.model = LensModel::Fisheye62;
    k.lens.fx = k.lens.fy = pc[0];
    k.lens.cx = pc[1];
    k.lens.cy = pc[2];
    const JVal *model = proj->get("Model");
    if (model && model->t == JVal::Str && model->s == "PinholeXY") {
      if (pc.size() != 4 || !std::isfinite(pc[0]) || !std::isfinite(pc[1]) || !std::isfinite(pc[2]) ||
          !std::isfinite(pc[3]) || pc[0] <= 0 || pc[1] <= 0) {
        if (error) *error = "PinholeXY coefficients are not 4 finite numbers [fx, fy, cx, cy] with fx, fy > 0";
        return false;
      }
      k.lens.model = LensModel::PinholeXY;
      k.lens.fx = pc[0];
      k.lens.fy = pc[1];
      k.lens.cx = pc[2];
      k.lens.cy = pc[3];
    }
    for (int j = 0; j < 6; j++) k.lens.k[j] = dc[j];
    k.lens.p[0] = dc[6];
    k.lens.p[1] = dc[7];
    k.ir_scale = sensor && sensor->t == JVal::Str && sensor->s == "OV7251" ? kIrScale : 1.0;
    k.valid = true;
    rig.cams[i] = k;
    n++;
  }
  if (!n) {
    if (error) *error = "no tracking camera calibration";
    return false;
  }
  return true;
}

}  // namespace lhsync
