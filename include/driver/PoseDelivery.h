// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include <mutex>
namespace alignment {
// The policy lock covers delivery too: a hand-off cannot overtake a routed pose.
template<class Pose, class Route, class Forward>
void DeliverPose(std::recursive_mutex& mutex, Pose pose, Route route, Forward forward) {
 std::lock_guard<std::recursive_mutex> guard(mutex);
 if (route(pose)) forward(pose);
}
}
