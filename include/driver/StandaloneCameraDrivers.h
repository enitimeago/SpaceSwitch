// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
namespace qlhs {
// Standalone drivers that do what the built-in cameras do: QuestLHSync, and LHSync, its successor from 2.0 on. The
// built-in cameras don't start while one is installed, and SpaceSwitch leaves every pose alone once one has loaded.
// "Standalone QuestLHSync" in names (Yield::StandaloneQuestLHSync and the like) means any of them.
struct StandaloneCameraDriver {
  const char* name;       // in driver.vrdrivermanifest
  const wchar_t* dll;     // lower case, in bin/win64
};
inline constexpr StandaloneCameraDriver StandaloneCameraDrivers[] = {
  {"questlhsync", L"driver_questlhsync.dll"},
  {"lhsync", L"driver_lhsync.dll"},
};
}
