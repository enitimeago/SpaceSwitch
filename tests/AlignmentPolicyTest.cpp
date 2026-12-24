// SPDX-License-Identifier: AGPL-3.0-only
#include "HeadsetIdentity.h"
#include "AlignmentOwnership.h"
#include "PoseDelivery.h"
#include "HeadsetProfilePolicy.h"
#include <atomic>
#include <cstdlib>
#include <cstdio>
#include <mutex>
#include <thread>
#include <vector>
using namespace alignment;
static void check(bool ok) { if (!ok) std::abort(); }
static void wait(const std::atomic<bool>& flag) { while (!flag.load()) std::this_thread::yield(); }
static void deliveryBoundary() {
 // Run for both an engine hand-off and a headset replacement. The callback is
 // paused after routing, at the exact gap that used to permit stale delivery.
 for (int transition = 0; transition < 2; ++transition) {
  std::recursive_mutex mutex;
  std::atomic<bool> routed{false}, release{false}, attempted{false};
  std::vector<int> delivered;
  int current = 1;
  std::thread old([&] {
   DeliverPose(mutex, 0, [&](int& pose) { pose = current; }, [&](int pose) {
    routed = true;
    wait(release);
    delivered.push_back(pose);
   });
  });
  wait(routed);
  std::thread handoff([&] {
   std::unique_lock<std::recursive_mutex> guard(mutex, std::defer_lock);
   check(!guard.try_lock()); // Cannot change policy/identity before old delivery.
   attempted = true;
   guard.lock();
   check(delivered.size() == 1 && delivered[0] == 1);
   current = transition == 0 ? 2 : 3;
   DeliverPose(mutex, 0, [&](int& pose) { pose = current; },
    [&](int pose) { delivered.push_back(pose); });
  });
  wait(attempted); release = true;
  old.join(); handoff.join();
  check(delivered.size() == 2 && delivered[0] == 1 && delivered[1] == current);
  // A pose that routing leaves alone is delivered too, once.
  int untouched = 0;
  DeliverPose(mutex, 7, [](int&) {}, [&](int pose) { check(pose == 7); ++untouched; });
  check(untouched == 1);
 }
}
int main() {
 HeadsetIdentity identity;
 check(!identity.Observe("", "", "", false));
 check(!identity.pending); // Early lighthouse callback cannot suppress Automatic.
 check(!identity.Observe("A", "", "streamer", false));
 check(!identity.pending && !identity.Accepts("A"));
 check(!identity.Observe("A", "model", "streamer", true));
 check(!identity.pending && identity.Accepts("A")); // No overlay needed.
 check(!identity.Observe("A", "", "streamer", false));
 check(!identity.pending && !identity.Accepts("A")); // Failed property read.
 check(!identity.Observe("", "", "", false));
 check(!identity.pending);
 check(!identity.Observe("A", "model", "streamer", true));
 check(!identity.pending); // Recovery must not latch camera restart.
 check(identity.Observe("B", "", "streamer", false));
 check(identity.pending && !identity.Accepts("B")); // Block old alignment early.
 check(!identity.Observe("B", "model", "streamer", true));
 check(identity.pending && identity.Accepts("B") && !identity.Accepts("A"));
 identity.pending = false; // Accepted B policy.
 check(!identity.Observe("B", "model", "streamer", true));
 check(!identity.pending);
 // A Steam Frame renames itself ("Steam Frame" -> "Deckard MP") under the same
 // serial a second after it appears: not a replacement.
 check(!identity.Observe("B", "new model", "new streamer", true));
 check(!identity.pending && identity.Accepts("B"));
 check(identity.Observe("C", "new model", "new streamer", true));
 check(identity.pending); // Another serial is another headset.
 // Camera engine restart latch. Before the engine looks at device 0, nothing is bound.
 check(RestartVerdict(false, "", "B", true, false) == Restart::Keep);
 check(RestartVerdict(false, "", "", false, false) == Restart::Keep);
 // Bound to A: A -> B latches once, B -> A clears, A again does nothing.
 check(RestartVerdict(true, "A", "A", false, false) == Restart::Keep);
 check(RestartVerdict(true, "A", "B", true, false) == Restart::Latch);
 check(RestartVerdict(true, "A", "B", false, true) == Restart::Keep);
 check(RestartVerdict(true, "A", "A", true, true) == Restart::Clear);
 check(RestartVerdict(true, "A", "A", false, false) == Restart::Keep);
 // A -> placeholder P -> B: still not the bound headset, the latch stays.
 check(RestartVerdict(true, "A", "P", true, false) == Restart::Latch);
 check(RestartVerdict(true, "A", "B", true, true) == Restart::Keep);
 // Bound to a placeholder P (the engine set it aside): the real headset needs a restart.
 check(RestartVerdict(true, "P", "A", true, false) == Restart::Latch);
 // An unreadable observed serial neither latches nor clears.
 check(RestartVerdict(true, "A", "", false, false) == Restart::Keep);
 check(RestartVerdict(true, "A", "", false, true) == Restart::Keep);
 // An unreadable bound serial: only HeadsetIdentity's change can latch, and nothing clears.
 check(RestartVerdict(true, "", "A", false, false) == Restart::Keep);
 check(RestartVerdict(true, "", "B", true, false) == Restart::Latch);
 check(RestartVerdict(true, "", "A", true, true) == Restart::Keep);
 // A renamed headset end to end: same serial, so no change and no latch.
 {
  HeadsetIdentity frame;
  check(!frame.Observe("F", "Steam Frame", "cv", true));
  bool changed = frame.Observe("F", "Deckard MP", "cv", true);
  check(!changed && !frame.pending);
  check(RestartVerdict(true, "F", "F", changed, false) == Restart::Keep);
 }
 for (bool pending : {false, true}) {
  check(GateProfile(Owner::External, pending) == Owner::External);
  for (auto owner : {Owner::Nobody, Owner::Camera, Owner::Lighthouse})
   check(GateProfile(owner, pending) == (pending ? Owner::Nobody : owner));
 }
 // Reproduce replacement before A ever has a complete identity. A may
 // already hold a camera alignment (e.g. unrestricted ALVR classification).
 for (bool completeB : {false, true}) {
  HeadsetIdentity partial;
  Inputs camera; camera.holding = true;
  check(!partial.Observe("A", "", "streamer", false));
  check(!partial.pending && Decide(camera) == Owner::Camera);
  check(partial.Observe("B", completeB ? "modelB" : "", "streamer", completeB));
  check(partial.pending); // Production immediately latches restart and resets poses.
  check(GateProfile(Decide(camera), partial.pending) == Owner::Nobody);
  bool staleWorkerRequest = true; // Computed before B's serial became available.
  check(!CameraEffectsEnabled(staleWorkerRequest, false,
                             GateProfile(Decide(camera), partial.pending)));
  if (!completeB) {
   check(!partial.Accepts("B"));
   check(!partial.Observe("B", "modelB", "streamer", true));
  }
  check(partial.pending && partial.Accepts("B")); // Completion cannot clear the gate.
 }
 // Both effect enable callers (worker and pose path) must respect pending even
 // with a held transform; a stale request must not restore Relations.
 // Gravity is not an owner effect: it follows its setting whoever owns alignment.
 check(GravityEnabled(true, false) && !GravityEnabled(false, false));
 check(!GravityEnabled(true, true) && !GravityEnabled(false, true));
 for (auto owner : {Owner::Nobody, Owner::Lighthouse, Owner::Camera, Owner::External}) {
  check(!CameraEffectsEnabled(true, false, GateProfile(owner, true)));
  check(!CameraEffectsEnabled(false, false, owner));
  check(!CameraEffectsEnabled(true, true, owner));
  check(CameraEffectsEnabled(true, false, owner) == (owner == Owner::Camera));
 }
 // A's edited Cameras policy cannot authorize B's Lighthouse profile.
 std::string active = "A";
 Method method = Method::Cameras;
 bool editing = true, loaded = false;
 check(PrepareHeadsetProfile("B", active, false, editing,
  [&] { editing = false; }, [&](const std::string& serial) {
   check(!editing); active = serial; method = Method::Lighthouse; loaded = true;
  }));
 check(loaded && active == "B" && method == Method::Lighthouse);
 check(!PrepareHeadsetProfile("C", active, false, false,
  [] { check(false); }, [](const std::string&) { check(false); }));
 check(!PrepareHeadsetProfile("", active, true, false,
  [] { check(false); }, [](const std::string&) { check(false); }));
 deliveryBoundary();
 std::puts("identity, profile policy, external precedence and pose delivery passed");
}
