// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include <string>
namespace alignment {
class HeadsetIdentity {
 // Serial observations are independent of complete descriptive properties: the
 // camera engine can already align this headset before its model becomes readable.
 std::string serial_, describedSerial_, model_, system_;
 bool complete_ = false;
public:
 bool pending = false;
 bool Observe(const std::string& serial, const std::string& model,
              const std::string& system, bool complete) {
  complete_ = complete && !serial.empty() && !model.empty() && !system.empty();
  bool changed = false;
  if (!serial.empty()) {
   changed = !serial_.empty() && serial != serial_;
   serial_ = serial;
  }
  if (complete_) {
   // Missing properties never overwrite the last complete description. Filling
   // them in for the first time is discovery, not another headset replacement.
   changed = changed || (describedSerial_ == serial &&
                         (model != model_ || system != system_));
   describedSerial_ = serial; model_ = model; system_ = system;
  }
  if (changed) pending = true;
  return changed;
 }
 bool Accepts(const std::string& serial) const {
  return complete_ && !serial.empty() && serial == serial_;
 }
};
}
