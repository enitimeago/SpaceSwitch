// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
// What the driver tells the overlay about alignment. The driver decides all of it at once (alignment::Current), so
// the overlay only has to say it. Sent over the pipe: any change here needs a protocol::Version bump.
namespace alignment {
// Chosen in each headset's profile, which saves it as a number: never renumber these.
enum class Method { Automatic = 0, Cameras = 1, Lighthouse = 2 };
enum class State {
  Waiting,      // nobody aligns yet; resolves by itself. Also what a zeroed status says, with no reason
  Unavailable,  // nobody aligns: cameras are chosen but can't run until the user does something
  Lighthouse,   // Lighthouse calibration owns the poses
  Cameras,      // the built-in cameras own the poses, though they may still be looking for an alignment
  StandingBy,   // another driver is loaded, so this one leaves every pose alone for the session
};
enum class Reason {
  None,
  ProfilePending,         // Waiting: the headset changed and its profile isn't here yet
  HeadsetModule,          // Waiting: the headset's camera module hasn't answered
  CamerasUnavailable,     // Unavailable: CameraAvailability says why
  StandaloneQuestLHSync,  // StandingBy: or LHSync, its successor
  UpstreamSpaceSync,      // StandingBy
};
// Whether the built-in cameras can run, whoever owns the poses.
enum class CameraAvailability {
  NotStarted,           // or stopped again
  Available,
  Disabled,             // driver_questlhsync.enable is false
  StandaloneInstalled,  // a standalone QuestLHSync or LHSync is registered with SteamVR
  OtherDriverLoaded,    // Reason names it
  CheckFailed,          // couldn't find out about other drivers, so stayed out of their way
  RestartRequired,      // bound to another headset until SteamVR restarts
  WiredHeadset,
  UnsupportedHeadset,
  StartFailed,          // the driver log says why
};
// The engine was started. It may still have nothing to do with this headset.
constexpr bool CamerasStarted(CameraAvailability c) {
  return c == CameraAvailability::Available || c == CameraAvailability::RestartRequired ||
         c == CameraAvailability::WiredHeadset || c == CameraAvailability::UnsupportedHeadset;
}
}
