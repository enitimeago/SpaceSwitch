// A JSON list of tracking camera calibrations, as some headset parts send it (headset rig parsers use it).
#pragma once
#include <string>

#include "core/rig/rig.h"
#include "core/util/json.h"

namespace lhsync {

// Each entry: Id, ImageSize [w, h], DeviceFromCamera (4 x 4, row-major, camera to device), Projection (Coefficients
// [f, cx, cy]; Model "PinholeXY": [fx, fy, cx, cy]), Distortion (Coefficients k1..k6, p1, p2: Fisheye62), Shutter.Type
// ("Rolling" entries are skipped) and SensorType ("OV7251": ir_scale 1 / 1.00434). rig is reset and holds the cameras.
// false with *error when no entry is usable or a PinholeXY projection is malformed.
bool ParseCameraList(const JVal &cams, CameraRig &rig, std::string *error);

}  // namespace lhsync
