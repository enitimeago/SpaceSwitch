// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include "AlignmentStatus.h"
namespace alignment {
enum class Owner { Nobody, Lighthouse, Camera, External };
// Why the owner is External: another driver loaded in vrserver aligns this session, so this one leaves
// every pose alone. The pose path and the status the overlay reads both come from this one answer.
enum class Yield { None, StandaloneQuestLHSync, UpstreamSpaceSync };
struct Inputs {
  bool enabled = true;
  bool external = false;
  Method method = Method::Automatic;
  bool connecting = false, hiding = false, holding = false;
};
constexpr Owner Decide(Inputs s) {
  if (s.external) return Owner::External;
  if (s.enabled && s.method != Method::Lighthouse && (s.connecting || s.hiding || s.holding)) return Owner::Camera;
  return s.method == Method::Cameras ? Owner::Nobody : Owner::Lighthouse;
}
constexpr Owner GateProfile(Owner owner, bool pending) {
 return owner == Owner::External ? owner : pending ? Owner::Nobody : owner;
}
struct Status {
  State state = State::Waiting;
  Reason reason = Reason::None;
  CameraAvailability cameras = CameraAvailability::NotStarted;
};
// The owner put in words for the overlay. It explains a decision already made, so it can't disagree with it: owner,
// yield and pending have to be the ones that decision came from.
constexpr Status Describe(Owner owner, Yield yield, bool pending, CameraAvailability cameras) {
  switch (owner) {
    case Owner::External:
      return {State::StandingBy, yield == Yield::UpstreamSpaceSync ? Reason::UpstreamSpaceSync : Reason::StandaloneQuestLHSync, cameras};
    case Owner::Lighthouse: return {State::Lighthouse, Reason::None, cameras};
    case Owner::Camera: return {State::Cameras, Reason::None, cameras};
    case Owner::Nobody: break;
  }
  // Before the cameras: the new profile may not want them at all.
  if (pending) return {State::Waiting, Reason::ProfilePending, cameras};
  if (cameras == CameraAvailability::Available) return {State::Waiting, Reason::HeadsetModule, cameras};
  return {State::Unavailable, Reason::CamerasUnavailable, cameras};
}
constexpr bool CameraEffectsEnabled(bool requested, bool off, Owner effectiveOwner) {
 return requested && !off && effectiveOwner == Owner::Camera;
}
// Gravity levelling only feeds the camera fit and never moves a device, so it
// follows its setting rather than the owner. Off: wired headset or shutdown.
constexpr bool GravityEnabled(bool setting, bool off) { return setting && !off; }
}
