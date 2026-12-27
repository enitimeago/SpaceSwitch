// Rig parser of the Quest headsets: Meta's camera calibration file.
#include <cctype>
#include <string>

#include "core/rig/camera_list.h"
#include "core/rig/registry.h"
#include "core/rig/rig.h"
#include "core/util/json.h"

namespace {

using lhsync::CameraRig;
using lhsync::JVal;
using lhsync::RigTraits;

constexpr double kQuest50 = 3 / 37.5;  // s, short-frame period at 37.5 fps (mains 50 Hz)
constexpr double kQuest60 = 3 / 45.0;  // s, short-frame period at 45 fps (mains 60 Hz)

bool Accepts(const JVal &payload) {
  const JVal *cams = payload.get("CameraCalibration");
  return payload.get("kind") == nullptr && cams && cams->t == JVal::Arr;
}

bool Parse(const JVal &root, CameraRig &rig, RigTraits &traits, std::string *error) {
  if (!Accepts(root)) {
    if (error) *error = "no CameraCalibration list";
    return false;
  }
  const JVal *cams = root.get("CameraCalibration");
  if (!lhsync::ParseCameraList(*cams, rig, error)) return false;
  const JVal *dev = root.get("Device"), *type = dev ? dev->get("DeviceType") : nullptr;
  if (type && type->t == JVal::Str)
    for (char ch : type->s) rig.codename += (char)tolower((unsigned char)ch);
  traits = RigTraits();
  traits.grid_periods_s = {kQuest50, kQuest60};
  return true;
}

}  // namespace

extern const lhsync::RigParser kRig_quest = {"quest", Accepts, Parse};
