// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include "AlignmentStatus.h"
// How the overlay words the driver's alignment status. Translated where shown (Localization.cpp); every text here
// has to be in there, which alignment_text_test checks.
namespace alignment {
// Lighthouse calibration has nothing to do for now. Not until the driver has said so: a zeroed status says nothing.
constexpr bool LighthouseIdle(State state, Reason reason) {
  return state != State::Lighthouse && !(state == State::Waiting && reason == Reason::None);
}
// Why the cameras can't run, short enough for the calibration circle. nullptr if they can, or nothing is known.
constexpr const char* CameraProblem(CameraAvailability cameras) {
  switch (cameras) {
    case CameraAvailability::Disabled: return "Disabled by driver_questlhsync.enable";
    case CameraAvailability::StandaloneInstalled: return "Standalone QuestLHSync or LHSync is installed";
    case CameraAvailability::OtherDriverLoaded: return "Another alignment driver is loaded";
    case CameraAvailability::CheckFailed: return "Couldn't check for other camera drivers";
    case CameraAvailability::StartFailed: return "The cameras couldn't start";
    case CameraAvailability::RestartRequired: return "Headset changed: restart SteamVR";
    case CameraAvailability::WiredHeadset: return "Camera alignment is off for a wired headset.";
    case CameraAvailability::UnsupportedHeadset: return "The cameras don't support this headset";
    case CameraAvailability::NotStarted:
    case CameraAvailability::Available: break;
  }
  return nullptr;
}
// The same with what to do about it. nullptr as well if another driver is loaded: Reason names it, so say that.
constexpr const char* CameraHelp(CameraAvailability cameras) {
  switch (cameras) {
    case CameraAvailability::Disabled: return "Cameras disabled by driver_questlhsync.enable. Restart SteamVR after enabling.";
    case CameraAvailability::StandaloneInstalled: return "Built-in cameras unavailable. Unregister standalone QuestLHSync or LHSync and restart SteamVR; check the driver log.";
    case CameraAvailability::CheckFailed: return "Built-in cameras unavailable: SpaceSwitch couldn't check for other camera drivers. Restart SteamVR; if it persists, check the driver log.";
    case CameraAvailability::StartFailed: return "Built-in cameras couldn't start. Restart SteamVR; if it persists, check the driver log.";
    case CameraAvailability::RestartRequired: return "Headset changed: restart SteamVR to use cameras.";
    case CameraAvailability::WiredHeadset: return "Camera alignment is off for a wired headset.";
    case CameraAvailability::UnsupportedHeadset: return "Camera alignment is unavailable for this headset; lighthouse devices are left alone.";
    case CameraAvailability::OtherDriverLoaded:
    case CameraAvailability::NotStarted:
    case CameraAvailability::Available: break;
  }
  return nullptr;
}
struct Text { const char *headline, *detail; };
// For any state but Lighthouse, whose status depends on the calibration.
constexpr Text StatusText(State state, Reason reason, CameraAvailability cameras) {
  constexpr const char* choose = "Select Lighthouse calibration to calibrate.";
  switch (state) {
    case State::StandingBy:
      if (reason == Reason::UpstreamSpaceSync) return {"SpaceSync is also installed", "Uninstall SpaceSync, then restart SteamVR"};
      // Only known to be loaded: LHSync leaves poses alone until a headset has connected.
      return {"Standalone camera driver loaded", "SpaceSwitch is standing by; this choice has no effect."};
    // Not that they are aligning: they own the poses while still connecting. The Camera tab has the details.
    case State::Cameras: return {"Cameras are in use", choose};
    case State::Unavailable: {
      const char* problem = CameraProblem(cameras);
      return {"Cameras can't be used", problem ? problem : choose};
    }
    case State::Waiting:
      if (reason == Reason::ProfilePending) return {"Loading this headset's profile", ""};
      if (reason == Reason::HeadsetModule) return {"Waiting for the headset module.", choose};
      break;
    case State::Lighthouse: break;
  }
  return {"", ""};
}
}
