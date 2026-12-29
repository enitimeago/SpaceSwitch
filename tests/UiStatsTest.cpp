// SPDX-License-Identifier: AGPL-3.0-only
#include "UiStats.h"

#include <cstdio>
#include <cstdlib>

static void Check(bool ok, const char* what, const std::string& line = {})
{
	if (ok)
		return;
	std::printf("FAILED: %s\n%s\n", what, line.c_str());
	std::exit(1);
}

static bool Has(const std::string& line, const char* text) { return line.find(text) != std::string::npos; }

int main()
{
	constexpr uint64_t ms = 1'000'000;
	using Window = UiStats::Window;
	using Dashboard = UiStats::Dashboard;
	const UiStats::State open{ Window::Visible, Dashboard::OurTab }, away{ Window::Minimized, Dashboard::Closed };

	UiStats stats;
	uint64_t now = 1000 * ms;
	constexpr uint64_t cycles = 9000 * ms; // the process's total at the start
	// 100 loops a second for 5 s, rendering every second one; 1 Mcycle per loop.
	for (int i = 0; i < 500; ++i, now += 10 * ms)
	{
		Check(!stats.Loop(now, cycles + i * ms, open), "no line before the interval is over");
		if (i % 5 == 0)
			stats.CalibrationTicked(now, 5 * ms);
		if (i % 2 == 0)
		{
			stats.Rendered(i < 100 ? RedrawSchedule::Reason::Input : RedrawSchedule::Reason::Refresh, i == 0 ? 3 * ms : 1 * ms, 6 * ms, 2 * ms);
			stats.CopiedToWindow(4 * ms, i != 0);
			stats.SentToSteamVR(7 * ms, i != 0);
		}
		stats.PassDone(i % 2 == 0 ? 9 * ms : 1 * ms);
	}
	auto line = stats.Loop(now, cycles + 500 * ms, away);
	Check(line.has_value(), "a line after the interval");
	Check(Has(*line, "window visible, dashboard our tab, 5.0 s"), "the state the numbers are about, not the new one", *line);
	Check(Has(*line, "loops 100.0, rendered 50.0, presented 49.8, sent to SteamVR 49.8, CPU 100.0 Mcycles"), "rates", *line);
	Check(Has(*line, "whole pass 5.00/9.00 ms, UI build 1.01/3.00 ms, Vulkan record 6.00/6.00 ms, GPU wait 2.00/2.00 ms, "
		"window 4.00/4.00 ms, SteamVR submit 7.00/7.00 ms, calibration tick 5.00/5.00 ms"), "times", *line);
	Check(Has(*line, "calibration ticks 20.0/s, longest gap 50 ms"), "calibration ticks", *line);
	Check(Has(*line, "frames drawn for: input 50, refresh 200"), "reasons", *line);

	// A change of state ends the interval early. The tick gap counts from the last tick of the previous one.
	stats.CalibrationTicked(now + 200 * ms, 5 * ms);
	line = stats.Loop(now + 1000 * ms, 0, open);
	Check(line.has_value(), "a line when the state changes");
	Check(Has(*line, "window minimized, dashboard closed, 1.0 s"), "short interval", *line);
	Check(Has(*line, "loops 1.0, rendered 0.0") && Has(*line, "UI build -, Vulkan record -, GPU wait -, window -, SteamVR submit -,"),
		"nothing rendered", *line);
	Check(Has(*line, "CPU - Mcycles"), "CPU unknown at the end", *line);
	Check(Has(*line, "longest gap 250 ms"), "gap across intervals", *line);

	line = stats.Loop(now + 6000 * ms, cycles + 500 * ms, open);
	Check(line && Has(*line, "calibration ticks 0.0/s, longest gap -"), "no ticks", line.value_or(""));
	Check(Has(*line, "CPU - Mcycles"), "CPU unknown at the start", *line);

	// Switching the statistics off keeps what the unfinished interval had, once.
	stats.Rendered(RedrawSchedule::Reason::Shown, 1 * ms, 1 * ms, 1 * ms);
	line = stats.Flush(now + 8000 * ms, cycles + 700 * ms);
	Check(line && Has(*line, "window visible, dashboard our tab, 2.0 s") && Has(*line, "rendered 0.5") && Has(*line, "CPU 100.0 Mcycles"),
		"unfinished interval", line.value_or(""));
	Check(!stats.Flush(now + 9000 * ms, cycles + 700 * ms), "nothing left after a flush");
	Check(!UiStats().Flush(now, cycles), "nothing before the first loop");
	std::printf("%s\n", line->c_str());
	return 0;
}
