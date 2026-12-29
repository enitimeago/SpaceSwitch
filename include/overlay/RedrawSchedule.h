// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <cstdint>

// When the overlay draws. Not at all while nobody can see it. Otherwise at the full rate while something moves
// or the user does something, and a few times a second the rest of the time. That slow refresh is what shows new
// data (device lists, driver status, base stations), so none of its sources have to report changes.
// Times are in nanoseconds and come from the caller.
class RedrawSchedule
{
public:
	// Window is for frames the window system asks for, outside the main loop.
	enum class Reason { None, Shown, Input, Animation, Calibration, Refresh, Window, Count };

	struct Inputs
	{
		bool windowVisible = false;    // on the desktop, not minimized
		bool dashboardVisible = false; // our tab is the open one
		bool calibrating = false;
		bool animating = false;        // the last frame had something moving
	};

	static constexpr uint64_t RefreshNs = 100'000'000;
	// How long input keeps the full rate: ImGui spreads quick events over several frames.
	static constexpr uint64_t InputNs = 500'000'000;

	void Input(uint64_t now) { lastInput_ = now; hadInput_ = true; }

	// Once per pass of the main loop. The caller draws unless this is None.
	Reason Next(uint64_t now, const Inputs& in)
	{
		const Reason reason = Decide(now, in);
		window_ = in.windowVisible;
		dashboard_ = in.dashboardVisible;
		if (reason != Reason::None)
			lastDraw_ = now;
		return reason;
	}

	// Whether the loop should run at the full rate after this. Refreshes alone don't need it.
	static bool FullRate(Reason reason) { return reason != Reason::None && reason != Reason::Refresh; }

private:
	Reason Decide(uint64_t now, const Inputs& in) const
	{
		if (!in.windowVisible && !in.dashboardVisible)
			return Reason::None;
		if ((in.windowVisible && !window_) || (in.dashboardVisible && !dashboard_))
			return Reason::Shown;
		if (hadInput_ && now - lastInput_ < InputNs)
			return Reason::Input;
		if (in.calibrating)
			return Reason::Calibration;
		if (in.animating)
			return Reason::Animation;
		return now - lastDraw_ >= RefreshNs ? Reason::Refresh : Reason::None;
	}

	bool window_ = false, dashboard_ = false, hadInput_ = false;
	uint64_t lastInput_ = 0, lastDraw_ = 0;
};
