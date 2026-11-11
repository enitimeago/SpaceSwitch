// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include <string>
namespace alignment {
class HeadsetIdentity {
 std::string serial_, model_, system_;
 bool complete_ = false;
public:
 bool pending = false;
 // Failed reads never establish or replace an identity. A readable new serial can
 // suspend old alignment while the remaining identity properties become available.
 bool Observe(const std::string& serial, const std::string& model,
              const std::string& system, bool complete) {
  complete_ = complete && !serial.empty() && !model.empty() && !system.empty();
  if (!serial_.empty() && !serial.empty() && serial != serial_) pending = true;
  if (!complete_) return false;
  bool first = serial_.empty();
  bool changed = !first && (serial != serial_ || model != model_ || system != system_);
  serial_ = serial; model_ = model; system_ = system;
  if (first) pending = false; // Automatic works before the overlay has sent policy.
  else if (changed) pending = true;
  return changed;
 }
 bool Accepts(const std::string& serial) const {
  return complete_ && !serial.empty() && serial == serial_;
 }
};
}
