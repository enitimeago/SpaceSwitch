// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <algorithm>
#include <cmath>

// Glides a scrolled page to where the mouse wheel sent it. ImGui rounds the scroll position to whole pixels, so
// the exact one is kept here: continuing from the rounded one would get stuck a few pixels short, still moving
// as far as Moving() can tell, and the overlay would never stop drawing at the full rate.
class SmoothScroll
{
public:
	// Once per frame. current is ImGui's position, wheelPx how far the wheel moved the page in this frame.
	// Returns the position to give ImGui.
	float Step(float current, float wheelPx, float maxScroll, float deltaTime)
	{
		// Moved by something else, such as the scrollbar. Rounding alone makes half a pixel at most.
		if (std::abs(current - position_) > 0.75f)
			Reset(current);
		target_ = (std::clamp)(target_ + wheelPx, 0.0f, (std::max)(maxScroll, 0.0f));
		position_ += (target_ - position_) * (1.0f - std::exp(-deltaTime / 0.055f));
		if (std::abs(target_ - position_) < 0.5f)
			position_ = target_;
		return position_;
	}

	// For another page, or one that was moved: stay where it is.
	void Reset(float current) { position_ = target_ = current; }

	bool Moving() const { return position_ != target_; }

private:
	float position_ = 0.0f, target_ = 0.0f;
};
