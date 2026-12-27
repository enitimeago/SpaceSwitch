#include "AlignmentOwnership.h"
#include "AlignmentPoseState.h"
#include <cstdio>
#include <initializer_list>
#include <cstdlib>
using namespace alignment;
void check(bool ok) { if (!ok) { std::fputs("ownership test failed\n", stderr); std::exit(1); } }
int main() {
 for (auto method : {Method::Automatic, Method::Cameras, Method::Lighthouse})
 for (unsigned bits=0; bits<32; ++bits) {
   Inputs s{bool(bits&1),bool(bits&2),method,bool(bits&4),bool(bits&8),bool(bits&16)};
   auto want = s.external ? Owner::External :
     s.enabled && method != Method::Lighthouse && (s.connecting||s.hiding||s.holding) ? Owner::Camera :
     method == Method::Cameras ? Owner::Nobody : Owner::Lighthouse;
   check(Decide(s)==want);
 }
 Inputs s;
 check(Decide(s)==Owner::Lighthouse);
 s.connecting=true; check(Decide(s)==Owner::Camera);
 s.holding=true; s.connecting=false; // Pause, then lost link: holding wins.
 check(Decide(s)==Owner::Camera);
 s.external=true; check(Decide(s)==Owner::External);
 s.external=false; s.holding=false;
 check(Decide(s)==Owner::Lighthouse);
 s.method=Method::Cameras; check(Decide(s)==Owner::Nobody);
 s.holding=true; check(Decide(s)==Owner::Camera);
 s.enabled=false; check(Decide(s)==Owner::Nobody);
 s.method=Method::Lighthouse; check(Decide(s)==Owner::Lighthouse);
 // What the overlay is told, for every decision.
 using Cam = CameraAvailability;
 for (auto cam : {Cam::NotStarted, Cam::Available, Cam::Disabled, Cam::StandaloneInstalled, Cam::OtherDriverLoaded,
                  Cam::CheckFailed, Cam::RestartRequired, Cam::WiredHeadset, Cam::UnsupportedHeadset, Cam::StartFailed}) {
   auto is = [&](Owner owner, Yield yield, bool pending, State state, Reason reason) {
     const auto got = Describe(owner, yield, pending, cam);
     check(got.state == state && got.reason == reason && got.cameras == cam);
   };
   is(Owner::Lighthouse, Yield::None, false, State::Lighthouse, Reason::None); // Healthy, whatever the cameras are.
   is(Owner::Camera, Yield::None, false, State::Cameras, Reason::None);
   is(Owner::Nobody, Yield::None, true, State::Waiting, Reason::ProfilePending);
   if (cam == Cam::Available) is(Owner::Nobody, Yield::None, false, State::Waiting, Reason::HeadsetModule);
   else is(Owner::Nobody, Yield::None, false, State::Unavailable, Reason::CamerasUnavailable);
   for (bool pending : {false, true}) {
     is(Owner::External, Yield::StandaloneQuestLHSync, pending, State::StandingBy, Reason::StandaloneQuestLHSync);
     is(Owner::External, Yield::UpstreamSpaceSync, pending, State::StandingBy, Reason::UpstreamSpaceSync);
   }
 }
 // Runtime method hand-off with a held camera alignment.
 s = {}; s.holding = true;
 check(Decide(s) == Owner::Camera);
 s.method = Method::Lighthouse; check(Decide(s) == Owner::Lighthouse);
 s.method = Method::Cameras; check(Decide(s) == Owner::Camera);
 s.enabled = false; check(Decide(s) == Owner::Nobody);
 s.method = Method::Automatic; check(Decide(s) == Owner::Lighthouse);
 // What a hand-off clears, on actual OneEuro filters. When it does is covered in driver_pose_path_test.
 struct Transform { bool enabled = true; double translation = 42; };
 Transform transforms[2];
 DeviceFilter filters[2];
 for (auto& f : filters) {
   f.valid = true;
   for (auto* v : {&f.translationFilter, &f.velocityFilter, &f.angularVelocityFilter,
                   &f.accelerationFilter, &f.angularAccelerationFilter}) v->filter({0,0,0}, .1);
   f.rotationFilter.filter({1,0,0,0}, .1);
 }
 ClearPoseState(transforms, filters);
 for (auto& t : transforms) check(!t.enabled);
 for (auto& f : filters) {
   check(!f.valid && !f.rotationFilter.initialized);
   for (auto* v : {&f.translationFilter, &f.velocityFilter, &f.angularVelocityFilter,
                   &f.accelerationFilter, &f.angularAccelerationFilter}) check(!v->initialized);
 }
 check(filters[0].translationFilter.filter({1,0,0}, .1).v[0] == 1); // Starts afresh, not from the old value.
 std::puts("ownership table and transitions passed");
}
