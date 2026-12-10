// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include <string>
namespace alignment {
class HeadsetIdentity {
 // Serial observations are independent of complete descriptive properties: the
 // camera engine can already align this headset before its model becomes readable.
 // Only the serial names a headset. Model and system strings are descriptive and
 // can change under the same device (a Steam Frame reports "Steam Frame" and a
 // second later "Deckard MP"), so they never count as a replacement.
 std::string serial_;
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
  if (changed) pending = true;
  return changed;
 }
 bool Accepts(const std::string& serial) const {
  return complete_ && !serial.empty() && serial == serial_;
 }
};
// What an observation of device 0 means for the camera engine's restart latch. The engine never reclassifies
// device 0, so it stays bound to the serial device 0 had when it looked (bound; "" if unreadable then).
// looked: the engine has classified device 0. serial: the observed one, "" when unreadable. changed:
// HeadsetIdentity saw another serial. latched: the latch is set now.
enum class Restart { Keep, Latch, Clear };
inline Restart RestartVerdict(bool looked, const std::string& bound, const std::string& serial,
                              bool changed, bool latched) {
 if (!looked) return Restart::Keep;      // nothing bound yet: a new serial is discovery, not a swap
 if (serial.empty()) return Restart::Keep;  // an unreadable serial says nothing either way
 bool other = bound.empty() ? changed : serial != bound;
 if (other) return latched ? Restart::Keep : Restart::Latch;
 // The bound headset is back. With an unreadable bound serial there is no telling, so the latch stays.
 return latched && !bound.empty() ? Restart::Clear : Restart::Keep;
}
}
