// Rig parser of the dummy headset module (headset module check). Accepts payloads with a "dummy_rig" object.
#include <string>

#include "core/rig/registry.h"

namespace {

bool Accepts(const lhsync::JVal &payload) {
  const lhsync::JVal *r = payload.get("dummy_rig");
  return r && r->t == lhsync::JVal::Obj;
}

bool Parse(const lhsync::JVal &payload, lhsync::CameraRig &, lhsync::RigTraits &traits, std::string *error) {
  if (!Accepts(payload)) {
    if (error) *error = "no dummy_rig object";
    return false;
  }
  const lhsync::JVal *r = payload.get("dummy_rig");
  const lhsync::JVal *exact = r->get("exact_time");
  traits.exact_time = exact && exact->t == lhsync::JVal::Bool && exact->b;
  traits.grid_periods_s = r->get("grid_periods_s") ? r->get("grid_periods_s")->nums() : std::vector<double>();
  return true;
}

}  // namespace

extern const lhsync::RigParser kRig_dummy = {"dummy", Accepts, Parse};
