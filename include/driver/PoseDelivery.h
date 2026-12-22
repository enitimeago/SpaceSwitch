// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include <mutex>
#include <type_traits>
namespace alignment {
// The policy lock covers delivery too: a hand-off cannot overtake a routed pose.
// Every pose is delivered, once. Routing may change it, but has no way to drop it: a device is hidden by
// marking its pose invalid.
template<class Pose, class Route, class Forward>
void DeliverPose(std::recursive_mutex& mutex, Pose pose, Route route, Forward forward) {
 std::lock_guard<std::recursive_mutex> guard(mutex);
 static_assert(std::is_void_v<decltype(route(pose))>, "routing cannot withhold a pose");
 route(pose);
 forward(pose);
}
}
