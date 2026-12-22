// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
namespace alignment {
enum class Method { Automatic, Cameras, Lighthouse };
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
constexpr bool CameraEffectsEnabled(bool requested, bool off, Owner effectiveOwner) {
 return requested && !off && effectiveOwner == Owner::Camera;
}
// Gravity levelling only feeds the camera fit and never moves a device, so it
// follows its setting rather than the owner. Off: wired headset or shutdown.
constexpr bool GravityEnabled(bool setting, bool off) { return setting && !off; }
}
