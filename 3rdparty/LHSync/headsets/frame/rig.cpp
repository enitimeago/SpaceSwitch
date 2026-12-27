// Rig parser of the Steam Frame.
#include <cmath>
#include <string>
#include <vector>

#include "core/math/mat.h"
#include "core/math/vec.h"
#include "core/rig/registry.h"
#include "core/rig/rig.h"
#include "core/util/json.h"

namespace {

using lhsync::CameraRig;
using lhsync::JVal;
using lhsync::M3;
using lhsync::RigTraits;
using lhsync::V3;

constexpr double kUpward = 0.1;  // y component (of 1) of the optical axis in head space above which a camera looks up

bool FramePose(const JVal *j, double scale, M3 &R, V3 &t) {
  if (!j) return false;
  const JVal *px = j->get("plus_x"), *pz = j->get("plus_z"), *pos = j->get("position");
  if (!px || !pz || !pos) return false;
  auto x = px->nums(), z = pz->nums(), p = pos->nums();
  if (x.size() != 3 || z.size() != 3 || p.size() != 3) return false;
  V3 X{x[0], x[1], x[2]}, Z{z[0], z[1], z[2]}, Y = lhsync::cross(Z, X);
  for (int r = 0; r < 3; r++) {
    R.m[r][0] = X[r];
    R.m[r][1] = Y[r];
    R.m[r][2] = Z[r];
  }
  t = V3{p[0], p[1], p[2]} * scale;
  return true;
}

bool Accepts(const JVal &payload) {
  const JVal *kind = payload.get("kind");
  return kind && kind->t == JVal::Str && kind->s == "steam_frame";
}

bool Parse(const JVal &root, CameraRig &rig, RigTraits &traits, std::string *error) {
  if (!Accepts(root)) {
    if (error) *error = "kind is not steam_frame";
    return false;
  }
  const JVal *xr = root.get("xrservice"), *dc = root.get("device_config");
  const JVal *cams = xr ? xr->get("cameras") : nullptr, *cv = dc ? dc->get("cv") : nullptr;
  M3 Rcc, Rch;
  V3 tcc, tch;
  if (!cams || cams->t != JVal::Arr || !cv || !FramePose(cv->get("cad_from_cal"), 1.0, Rcc, tcc) ||
      !FramePose(dc->get("head"), 1.0, Rch, tch)) {
    if (error) *error = "xrservice.cameras, device_config.cv.cad_from_cal or device_config.head missing";
    return false;
  }
  M3 Rhc = lhsync::T(Rch) * Rcc;  // head <- camera 0
  V3 thc = lhsync::T(Rch) * (tcc - tch);
  rig = CameraRig();
  int n = 0;
  for (size_t i = 0; i < cams->a.size() && i < (size_t)lhsync::kMaxCam; i++) {
    const JVal &c = cams->a[i];
    const JVal *ex = c.get("extrinsics"), *in = c.get("intrinsics");
    const JVal *units = ex ? ex->get("__units") : nullptr;
    double scale = units && units->t == JVal::Str && units->s == "mm" ? 1e-3 : 1.0;
    M3 Rk;
    V3 tk;
    if (!FramePose(ex, scale, Rk, tk) || !in || in->t != JVal::Arr) continue;
    const JVal *kb = nullptr;
    for (auto &m : in->a)
      if (m.get("cameraModel") && m.get("cameraModel")->s == "kb") kb = &m;
    if (!kb || !c.get("width") || !c.get("height")) continue;
    auto num = [&](const char *k) { return kb->get(k) ? kb->get(k)->num(NAN) : NAN; };
    lhsync::RigCamera k;
    lhsync::Lens &l = k.lens;
    k.w = (int)c.get("width")->num();
    k.h = (int)c.get("height")->num();
    l.model = lhsync::LensModel::Kb4;
    l.fx = num("fx");
    l.fy = num("fy");
    l.cx = num("cx");
    l.cy = num("cy");
    l.k[0] = num("k1");
    l.k[1] = num("k2");
    l.k[2] = num("k3");
    l.k[3] = num("k4");
    bool finite = std::isfinite(l.fx + l.fy + l.cx + l.cy + l.k[0] + l.k[1] + l.k[2] + l.k[3]) && l.fx > 0 && l.fy > 0;
    if (!finite || k.w <= 0 || k.h <= 0) continue;
    k.R = Rhc * Rk;
    k.t = Rhc * tk + thc;
    k.valid = true;
    rig.cams[i] = k;
    n++;
  }
  if (!n) {
    if (error) *error = "no camera in xrservice.cameras with kb intrinsics and extrinsics";
    return false;
  }
  // The cameras the headset part reads ("use", camera numbers: it reads a backup camera when one delivers another's
  // image); without them the cameras that look up.
  bool listed[lhsync::kMaxCam] = {};
  int nlisted = 0;
  if (const JVal *use = root.get("use"); use && use->t == JVal::Arr)
    for (auto &v : use->a) {
      double c = v.num(-1);
      if (!(c >= 0 && c < lhsync::kMaxCam) || c != (int)c) continue;
      int i = (int)c;
      if (rig.cams[i].valid && !listed[i]) listed[i] = true, nlisted++;
    }
  if (nlisted) {
    for (int i = 0; i < lhsync::kMaxCam; i++) rig.cams[i].use = listed[i];
  } else {
    int up = 0;
    for (auto &cam : rig.cams) up += cam.valid && cam.R.m[1][2] > kUpward;
    if (up)
      for (auto &cam : rig.cams) cam.use = cam.valid && cam.R.m[1][2] > kUpward;
  }
  rig.model = "Steam Frame";
  traits = RigTraits();
  traits.exact_time = true;
  traits.dim_dots = true;
  return true;
}

}  // namespace

extern const lhsync::RigParser kRig_frame = {"frame", Accepts, Parse};
