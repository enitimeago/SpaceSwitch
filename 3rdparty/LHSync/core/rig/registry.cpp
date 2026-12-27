#include "core/rig/registry.h"

#include <string>

#include "core/rig/rig.h"
#include "core/util/json.h"

namespace lhsync {

const RigParser *FindRigParser(const JVal &payload) {
  if (kRigLhsync.accepts(payload)) return &kRigLhsync;
  size_t n = 0;
  const RigParser *const *parsers = RigParsers(&n);
  for (size_t i = 0; i < n; i++)
    if (parsers[i]->accepts(payload)) return parsers[i];
  return nullptr;
}

bool ParseRig(const std::string &payload, CameraRig &rig, RigTraits &traits, std::string *error,
              std::string *parser_id) {
  JVal root;
  if (!JParse(payload, root)) {
    if (error) *error = "calibration payload is not JSON";
    return false;
  }
  const RigParser *p = FindRigParser(root);
  if (!p) {
    if (error) *error = "no rig parser accepts the calibration payload";
    return false;
  }
  if (parser_id) *parser_id = p->id;
  CameraRig r;
  RigTraits t;
  if (!p->parse(root, r, t, error)) return false;
  rig = r;
  traits = t;
  return true;
}

}  // namespace lhsync
