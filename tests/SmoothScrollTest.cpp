// SPDX-License-Identifier: AGPL-3.0-only
#include "SmoothScroll.h"

#include <cstdio>
#include <cstdlib>

static void Check(bool ok, const char* what, float hz = 0, float value = 0)
{
	if (ok)
		return;
	std::printf("FAILED: %s (%.0f Hz, %.3f)\n", what, hz, value);
	std::exit(1);
}

// What ImGui does with the position it is given.
static float ImGuiScroll(float wanted, float max) { return (std::min)(std::floor((std::max)(wanted, 0.0f) + 0.5f), max); }

int main()
{
	for (float hz : { 8.0f, 60.0f, 72.0f, 90.0f, 120.0f, 144.0f })
	{
		for (float target : { 110.0f, 137.5f, 55.25f, 3.0f })
		{
			SmoothScroll s;
			float current = ImGuiScroll(s.Step(0, target, 1000, 1 / hz), 1000);
			int frames = 1;
			for (; s.Moving() && frames < 10 * hz; ++frames)
			{
				const float last = current;
				current = ImGuiScroll(s.Step(current, 0, 1000, 1 / hz), 1000);
				Check(current >= last, "only moves towards the target", hz, current);
			}
			Check(!s.Moving() && frames <= hz + 1, "stops within a second", hz, (float)frames);
			Check(current == ImGuiScroll(target, 1000), "arrives", hz, current);
			for (int i = 0; i < 100; ++i)
				current = ImGuiScroll(s.Step(current, 0, 1000, 1 / hz), 1000);
			Check(!s.Moving() && current == ImGuiScroll(target, 1000), "stays there", hz, current);
			// And back, past the top.
			for (int i = 0; i < 2 * hz; ++i)
				current = ImGuiScroll(s.Step(current, i == 0 ? -500.0f : 0.0f, 1000, 1 / hz), 1000);
			Check(!s.Moving() && current == 0, "back to the top", hz, current);
		}
	}

	// Past the end of the page, whose height need not be whole.
	SmoothScroll s;
	float current = 0;
	for (int i = 0; i < 90; ++i)
		current = ImGuiScroll(s.Step(current, i == 0 ? 500.0f : 0.0f, 80.3f, 1 / 72.0f), 80.3f);
	Check(!s.Moving() && std::abs(current - 80.3f) < 0.5f, "stops at the end", 72, current);

	// The scrollbar, or a page that got shorter: taken over at once, even in the middle of a glide.
	s.Step(current, -60, 80.3f, 1 / 72.0f);
	Check(s.Moving(), "gliding");
	Check(s.Step(40, 0, 80.3f, 1 / 72.0f) == 40 && !s.Moving(), "moved by the scrollbar");
	Check(s.Step(0, 0, 0, 1 / 72.0f) == 0 && !s.Moving(), "nothing to scroll");
	s.Step(0, 110, 0, 1 / 72.0f);
	Check(!s.Moving(), "the wheel on a page that doesn't scroll");
	return 0;
}
