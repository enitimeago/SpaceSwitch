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
   DeliverPose(mutex, 0, [&](int& pose) { pose = current; return true; }, [&](int pose) {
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
   DeliverPose(mutex, 0, [&](int& pose) { pose = current; return true; },
    [&](int pose) { delivered.push_back(pose); });
  });
  wait(attempted); release = true;
  old.join(); handoff.join();
  check(delivered.size() == 2 && delivered[0] == 1 && delivered[1] == current);
  DeliverPose(mutex, 0, [](int&) { return false; }, [](int) { check(false); });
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
 check(!identity.Observe("B", "", "streamer", false));
 check(identity.pending && !identity.Accepts("B")); // Block old alignment early.
 check(identity.Observe("B", "model", "streamer", true));
 check(identity.pending && identity.Accepts("B") && !identity.Accepts("A"));
 identity.pending = false; // Accepted B policy.
 check(!identity.Observe("B", "model", "streamer", true));
 check(!identity.pending);
 check(identity.Observe("B", "new model", "streamer", true));
 check(identity.pending); // A complete, genuinely changed identity still matters.
 for (bool pending : {false, true}) {
  check(GateProfile(Owner::External, pending) == Owner::External);
  for (auto owner : {Owner::Nobody, Owner::Camera, Owner::SpaceSync})
   check(GateProfile(owner, pending) == (pending ? Owner::Nobody : owner));
 }
 // A's edited Cameras policy cannot authorize B's SpaceSync profile.
 std::string active = "A";
 Method method = Method::Cameras;
 bool editing = true, loaded = false;
 check(PrepareHeadsetProfile("B", active, false, editing,
  [&] { editing = false; }, [&](const std::string& serial) {
   check(!editing); active = serial; method = Method::SpaceSync; loaded = true;
  }));
 check(loaded && active == "B" && method == Method::SpaceSync);
 check(!PrepareHeadsetProfile("C", active, false, false,
  [] { check(false); }, [](const std::string&) { check(false); }));
 check(!PrepareHeadsetProfile("", active, true, false,
  [] { check(false); }, [](const std::string&) { check(false); }));
 deliveryBoundary();
 std::puts("identity, profile policy, external precedence and pose delivery passed");
}
