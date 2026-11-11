// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
namespace alignment {
enum class Method { Automatic, Cameras, SpaceSync };
enum class Owner { Nobody, SpaceSync, Camera, External };
struct Inputs {
  bool enabled = true;
  bool external = false;
  Method method = Method::Automatic;
  bool connecting = false, hiding = false, holding = false;
};
constexpr Owner Decide(Inputs s) {
  if (s.external) return Owner::External;
  if (s.enabled && s.method != Method::SpaceSync && (s.connecting || s.hiding || s.holding)) return Owner::Camera;
  return s.method == Method::Cameras ? Owner::Nobody : Owner::SpaceSync;
}
constexpr Owner GateProfile(Owner owner, bool pending) {
 return owner == Owner::External ? owner : pending ? Owner::Nobody : owner;
}
constexpr bool CameraEffectsEnabled(bool requested, bool off, Owner effectiveOwner) {
 return requested && !off && effectiveOwner == Owner::Camera;
}
constexpr bool ResetSpaceSync(Owner before, Owner after) { return before != after; }
}
