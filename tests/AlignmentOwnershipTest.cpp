#include "AlignmentOwnership.h"
#include "AlignmentPoseState.h"
#include <cstdio>
#include <initializer_list>
#include <cstdlib>
using namespace alignment;
void check(bool ok) { if (!ok) { std::fputs("ownership test failed\n", stderr); std::exit(1); } }
int main() {
 for (auto method : {Method::Automatic, Method::Cameras, Method::SpaceSync})
 for (unsigned bits=0; bits<32; ++bits) {
   Inputs s{bool(bits&1),bool(bits&2),method,bool(bits&4),bool(bits&8),bool(bits&16)};
   auto want = s.external ? Owner::External :
     s.enabled && method != Method::SpaceSync && (s.connecting||s.hiding||s.holding) ? Owner::Camera :
     method == Method::Cameras ? Owner::Nobody : Owner::SpaceSync;
   check(Decide(s)==want);
 }
 for (auto before : {Owner::Nobody, Owner::SpaceSync, Owner::Camera, Owner::External})
 for (auto after : {Owner::Nobody, Owner::SpaceSync, Owner::Camera, Owner::External})
   check(ResetSpaceSync(before, after) == (before != after));
 Inputs s;
 auto previous = Decide(s);
 check(previous==Owner::SpaceSync);
 s.connecting=true; check(Decide(s)==Owner::Camera);
 check(ResetSpaceSync(previous,Decide(s))); previous=Decide(s);
 s.holding=true; s.connecting=false; // Pause, then lost link: holding wins.
 check(Decide(s)==Owner::Camera); check(!ResetSpaceSync(previous,Decide(s)));
 s.external=true; check(Decide(s)==Owner::External); check(ResetSpaceSync(previous,Decide(s)));
 previous=Decide(s); s.external=false; s.holding=false;
 check(Decide(s)==Owner::SpaceSync); check(ResetSpaceSync(previous,Decide(s)));
 s.method=Method::Cameras; check(Decide(s)==Owner::Nobody);
 s.holding=true; check(Decide(s)==Owner::Camera);
 s.enabled=false; check(Decide(s)==Owner::Nobody);
 s.method=Method::SpaceSync; check(Decide(s)==Owner::SpaceSync);
 // Runtime method hand-off with a held camera alignment.
 s = {}; s.holding = true;
 check(Decide(s) == Owner::Camera);
 s.method = Method::SpaceSync; check(Decide(s) == Owner::SpaceSync);
 s.method = Method::Cameras; check(Decide(s) == Owner::Camera);
 s.enabled = false; check(Decide(s) == Owner::Nobody);
 s.method = Method::Automatic; check(Decide(s) == Owner::SpaceSync);
 // Exercise the production transition operation and actual OneEuro filters.
 struct Transform { bool enabled = true; double translation = 42; };
 Transform transforms[2];
 DeviceFilter filters[2];
 Owner owner = Owner::SpaceSync;
 bool otherState = true;
 for (auto& f : filters) {
   f.valid = true;
   for (auto* v : {&f.translationFilter, &f.velocityFilter, &f.angularVelocityFilter,
                   &f.accelerationFilter, &f.angularAccelerationFilter}) v->filter({0,0,0}, .1);
   f.rotationFilter.filter({1,0,0,0}, .1);
 }
 ChangeOwner(owner, Owner::Camera, transforms, filters, [&] { otherState = false; });
 check(!otherState);
 for (auto& t : transforms) check(!t.enabled);
 for (auto& f : filters) {
   check(!f.valid && !f.rotationFilter.initialized);
   for (auto* v : {&f.translationFilter, &f.velocityFilter, &f.angularVelocityFilter,
                   &f.accelerationFilter, &f.angularAccelerationFilter}) check(!v->initialized);
 }
 // Commands received while camera owns must also be cleared at the return.
 transforms[0].enabled = true;
 filters[0].translationFilter.filter({0,0,0}, .1);
 ChangeOwner(owner, Owner::SpaceSync, transforms, filters, [] {});
 check(!transforms[0].enabled);
 transforms[0].enabled = true; // Fresh command after the hand-off.
 check(filters[0].translationFilter.filter({1,0,0}, .1).v[0] == 1);
 ChangeOwner(owner, Owner::SpaceSync, transforms, filters, [] { check(false); });
 check(transforms[0].enabled); // Stable owner keeps current state.
 // A new headset must clear the prior profile even with the same owner.
 filters[0].translationFilter.filter({42,0,0}, .1);
 ChangeOwner(owner, Owner::SpaceSync, transforms, filters, [] {}, true);
 check(!transforms[0].enabled);
 check(filters[0].translationFilter.filter({1,0,0}, .1).v[0] == 1);
 std::puts("ownership table and transitions passed");
}
