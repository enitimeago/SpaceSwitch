// SPDX-License-Identifier: AGPL-3.0-only
#include "RedrawSchedule.h"

#include <cstdio>
#include <cstdlib>

using Reason = RedrawSchedule::Reason;

static void Check(bool ok, const char* what)
{
	if (ok)
		return;
	std::printf("FAILED: %s\n", what);
	std::exit(1);
}

int main()
{
	constexpr uint64_t ms = 1'000'000;
	const RedrawSchedule::Inputs hidden, window{ .windowVisible = true }, tab{ .dashboardVisible = true };
	const RedrawSchedule::Inputs both{ .windowVisible = true, .dashboardVisible = true };
	uint64_t now = 5000 * ms;
	RedrawSchedule s;

	// Hidden: never, whatever happens.
	s.Input(now);
	Check(s.Next(now, hidden) == Reason::None, "hidden, despite input");
	Check(s.Next(now, { .calibrating = true, .animating = true }) == Reason::None, "hidden, despite calibration and animation");
	now += 60'000 * ms;
	Check(s.Next(now, hidden) == Reason::None, "hidden for a minute");

	// Shown at once, also when a second place joins the first: SteamVR's copy can be old.
	Check(s.Next(now, window) == Reason::Shown, "window restored");
	Check(s.Next(now + 1 * ms, both) == Reason::Shown, "tab opened with the window visible");
	Check(s.Next(now + 2 * ms, window) == Reason::None, "tab closed");
	Check(s.Next(now + 3 * ms, tab) == Reason::Shown, "tab opened, window minimized");

	// Nothing going on: 10 times a second.
	now += 3 * ms;
	int drawn = 0;
	for (int i = 0; i < 400; ++i, now += 25 * ms)
		if (const Reason r = s.Next(now, tab); r != Reason::None)
		{
			Check(r == Reason::Refresh, "only refreshes when idle");
			++drawn;
		}
	Check(drawn >= 95 && drawn <= 100, "about 100 refreshes in 10 s");

	// Input: every pass for a while, then back to refreshes.
	s.Input(now);
	Check(s.Next(now, tab) == Reason::Input && s.Next(now + 1 * ms, tab) == Reason::Input, "input");
	Check(s.Next(now + 499 * ms, tab) == Reason::Input, "shortly after input");
	Check(s.Next(now + 500 * ms, tab) == Reason::None, "input over");
	Check(s.Next(now + 599 * ms, tab) == Reason::Refresh, "refresh counts from the last drawn frame");

	Check(s.Next(now + 600 * ms, { .windowVisible = true, .calibrating = true }) == Reason::Shown, "window shown");
	Check(s.Next(now + 601 * ms, { .windowVisible = true, .calibrating = true }) == Reason::Calibration, "calibrating");
	Check(s.Next(now + 602 * ms, { .windowVisible = true, .animating = true }) == Reason::Animation, "animating");

	Check(!RedrawSchedule::FullRate(Reason::None) && !RedrawSchedule::FullRate(Reason::Refresh), "idle rate");
	Check(RedrawSchedule::FullRate(Reason::Input) && RedrawSchedule::FullRate(Reason::Animation), "full rate");
	return 0;
}
