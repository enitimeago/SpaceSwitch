// What the app reads about the host while no service answers on the control endpoint.
#pragma once
#include <string>

namespace lhsync {

// true when the text of SteamVR's steamvr.vrsettings holds the section "driver_lhsync" with "enable": false or
// "blocked_by_safe_mode": true.
bool DriverOffInSettings(const std::string &vrsettings_text);

// Why no service answers, as a state code of the Status tab; "" when the app finds no reason.
std::string NoServiceReason();

}  // namespace lhsync
