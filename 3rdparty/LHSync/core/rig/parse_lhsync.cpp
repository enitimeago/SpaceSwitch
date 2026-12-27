// lhsync_rig: the headset-neutral calibration payload (reader and writer).
#include <cmath>
#include <string>
#include <vector>

#include "core/rig/registry.h"
#include "core/rig/rig.h"
#include "core/util/json.h"

namespace lhsync {

namespace {

bool Fail(std::string *error, const std::string &text) {
  if (error) *error = text;
  return false;
}

bool Finite(const std::vector<double> &v) {
  for (double x : v)
    if (!std::isfinite(x)) return false;
  return true;
}

bool IsStr(const JVal *v) { return v && v->t == JVal::Str; }

bool Accepts(const JVal &payload) {
  const JVal *kind = payload.get("kind");
  return IsStr(kind) && kind->s == "lhsync_rig";
}

bool ParseCamera(const JVal &c, size_t index, CameraRig &rig, std::string *error) {
  std::string where = "cameras[" + std::to_string(index) + "]: ";
  const JVal *id = c.get("id"), *size = c.get("size"), *lens = c.get("lens"), *pose = c.get("head_from_camera");
  if (!id || id->t != JVal::Num || !size || !lens || lens->t != JVal::Obj || !pose)
    return Fail(error, where + "id, size, lens and head_from_camera are required");
  int i = (int)id->n;
  if ((double)i != id->n || i < 0 || i >= kMaxCam) return Fail(error, where + "id is not an integer in 0..15");
  if (rig.cams[i].valid) return Fail(error, where + "id " + std::to_string(i) + " appears twice");
  std::vector<double> sz = size->nums(), T = pose->nums();
  if (size->t != JVal::Arr || sz.size() != 2 || !(sz[0] >= 1) || !(sz[1] >= 1))
    return Fail(error, where + "size is not [w, h] with w, h >= 1");
  if (pose->t != JVal::Arr || T.size() != 12 || !Finite(T))
    return Fail(error, where + "head_from_camera is not 12 finite numbers");
  RigCamera cam;
  cam.w = (int)sz[0];
  cam.h = (int)sz[1];
  if (const JVal *use = c.get("use")) {
    if (use->t != JVal::Bool) return Fail(error, where + "use is not true or false");
    cam.use = use->b;
  }
  if (const JVal *ir = c.get("ir_scale")) {
    if (ir->t != JVal::Num || !(ir->n > 0) || !std::isfinite(ir->n)) return Fail(error, where + "ir_scale is not > 0");
    cam.ir_scale = ir->n;
  }
  Lens &l = cam.lens;
  const JVal *model = lens->get("model");
  if (!IsStr(model) || !LensModelFromName(model->s, l.model)) return Fail(error, where + "unknown lens model");
  std::vector<double> f = lens->get("f") ? lens->get("f")->nums() : std::vector<double>();
  std::vector<double> cc = lens->get("c") ? lens->get("c")->nums() : std::vector<double>();
  std::vector<double> k = lens->get("k") ? lens->get("k")->nums() : std::vector<double>();
  std::vector<double> p = lens->get("p") ? lens->get("p")->nums() : std::vector<double>();
  size_t nk = (size_t)LensRadialTerms(l.model), np = (size_t)LensTangentialTerms(l.model);
  if (f.size() != 2 || !Finite(f) || !(f[0] > 0) || !(f[1] > 0))
    return Fail(error, where + "lens.f is not [fx, fy] with fx, fy > 0");
  if (cc.size() != 2 || !Finite(cc)) return Fail(error, where + "lens.c is not [cx, cy]");
  if (k.size() != nk || !Finite(k)) return Fail(error, where + "lens.k does not hold " + std::to_string(nk) + " terms");
  if (p.size() != np || !Finite(p)) return Fail(error, where + "lens.p does not hold " + std::to_string(np) + " terms");
  l.fx = f[0];
  l.fy = f[1];
  l.cx = cc[0];
  l.cy = cc[1];
  for (size_t j = 0; j < nk; j++) l.k[j] = k[j];
  for (size_t j = 0; j < np; j++) l.p[j] = p[j];
  for (int r = 0; r < 3; r++)
    for (int q = 0; q < 3; q++) cam.R.m[r][q] = T[r * 4 + q];
  cam.t = {T[3], T[7], T[11]};
  cam.valid = true;
  rig.cams[i] = cam;
  return true;
}

bool Parse(const JVal &root, CameraRig &rig, RigTraits &traits, std::string *error) {
  if (!Accepts(root)) return Fail(error, "kind is not lhsync_rig");
  const JVal *version = root.get("version");
  if (!version || version->t != JVal::Num || version->n != 1) return Fail(error, "lhsync_rig version is not 1");
  rig = CameraRig();
  traits = RigTraits();
  if (const JVal *h = root.get("headset")) {
    if (IsStr(h->get("model"))) rig.model = h->get("model")->s;
    if (IsStr(h->get("codename"))) rig.codename = h->get("codename")->s;
  }
  if (const JVal *fr = root.get("frames")) {
    if (const JVal *time = fr->get("time")) {
      if (!IsStr(time) || (time->s != "detection" && time->s != "exposure"))
        return Fail(error, "frames.time is not detection or exposure");
      traits.exact_time = time->s == "exposure";
    }
    if (const JVal *per = fr->get("periods_s")) {
      std::vector<double> v = per->nums();
      if (per->t != JVal::Arr || v.size() != per->a.size()) return Fail(error, "frames.periods_s is not a list");
      for (const JVal &e : per->a)
        if (e.t != JVal::Num || !(e.n > 0) || !std::isfinite(e.n))
          return Fail(error, "frames.periods_s holds a value that is not > 0");
      traits.grid_periods_s = v;
    }
  }
  if (const JVal *dots = root.get("dots")) {
    if (!IsStr(dots) || (dots->s != "bright" && dots->s != "dim")) return Fail(error, "dots is not bright or dim");
    traits.dim_dots = dots->s == "dim";
  }
  if (const JVal *px = root.get("blob_px_max")) {
    if (px->t != JVal::Num || !(px->n >= 1) || px->n != (double)(int)px->n)
      return Fail(error, "blob_px_max is not an integer >= 1");
    traits.blob_px_max = (int)px->n;
  }
  const JVal *cams = root.get("cameras");
  if (!cams || cams->t != JVal::Arr || cams->a.empty()) return Fail(error, "cameras is not a non-empty list");
  for (size_t i = 0; i < cams->a.size(); i++)
    if (!ParseCamera(cams->a[i], i, rig, error)) return false;
  return true;
}

}  // namespace

const RigParser kRigLhsync = {"lhsync_rig", Accepts, Parse};

std::string WriteLhsyncRig(const CameraRig &rig, const RigTraits &traits) {
  JsonWriter w;
  w.BeginObject().Key("kind").Str("lhsync_rig").Key("version").Int(1);
  w.Key("headset").BeginObject().Key("model").Str(rig.model).Key("codename").Str(rig.codename).EndObject();
  w.Key("frames").BeginObject().Key("time").Str(traits.exact_time ? "exposure" : "detection");
  w.Key("periods_s").BeginArray();
  for (double p : traits.grid_periods_s) w.Num(p);
  w.EndArray().EndObject();
  w.Key("dots").Str(traits.dim_dots ? "dim" : "bright");
  w.Key("blob_px_max").Int(traits.blob_px_max);
  w.Key("cameras").BeginArray();
  for (int i = 0; i < kMaxCam; i++) {
    const RigCamera &c = rig.cams[i];
    if (!c.valid) continue;
    const Lens &l = c.lens;
    w.BeginObject().Key("id").Int(i);
    w.Key("size").BeginArray().Int(c.w).Int(c.h).EndArray();
    w.Key("use").Bool(c.use).Key("ir_scale").Num(c.ir_scale);
    w.Key("lens").BeginObject().Key("model").Str(LensModelName(l.model));
    w.Key("f").BeginArray().Num(l.fx).Num(l.fy).EndArray();
    w.Key("c").BeginArray().Num(l.cx).Num(l.cy).EndArray();
    w.Key("k").BeginArray();
    for (int j = 0; j < LensRadialTerms(l.model); j++) w.Num(l.k[j]);
    w.EndArray();
    if (LensTangentialTerms(l.model)) {
      w.Key("p").BeginArray();
      for (int j = 0; j < LensTangentialTerms(l.model); j++) w.Num(l.p[j]);
      w.EndArray();
    }
    w.EndObject();
    w.Key("head_from_camera").BeginArray();
    for (int r = 0; r < 3; r++) {
      for (int q = 0; q < 3; q++) w.Num(c.R.m[r][q]);
      w.Num(c.t[r]);
    }
    w.EndArray().EndObject();
  }
  w.EndArray().EndObject();
  return w.str();
}

}  // namespace lhsync
