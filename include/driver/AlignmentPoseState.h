// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include "OneEuroFilter.h"
#include <windows.h>
namespace alignment {
struct DeviceFilter
	{
		bool valid = false;
		LARGE_INTEGER lastUpdate = {};
		oneeuro::Quat rotationFilter;
		oneeuro::Vec3 translationFilter;
		oneeuro::Vec3 velocityFilter;
		oneeuro::Vec3 angularVelocityFilter;
		oneeuro::Vec3 accelerationFilter;
		oneeuro::Vec3 angularAccelerationFilter;

		void reset()
		{
			valid = false;
			rotationFilter.reset();
			translationFilter.reset();
			velocityFilter.reset();
			angularVelocityFilter.reset();
			accelerationFilter.reset();
			angularAccelerationFilter.reset();
		}
	};
template<class Transforms, class Filters>
void ClearPoseState(Transforms& transforms, Filters& filters) {
 for (auto& transform : transforms) transform.enabled = false;
 for (auto& filter : filters) filter.reset();
}
}
