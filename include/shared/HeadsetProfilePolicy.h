// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include <string>
// Load the connected headset before its serial can authorize any policy. Discard
// the previous headset's unsaved edits; other calibration states must wait.
template<class EndEditing, class Load>
bool PrepareHeadsetProfile(const std::string& connected, const std::string& active,
                          bool idle, bool editing, EndEditing endEditing, Load load) {
 if (connected.empty()) return false;
 if (connected == active) return true;
 if (!idle && !editing) return false;
 if (editing) endEditing();
 load(connected);
 return true;
}
