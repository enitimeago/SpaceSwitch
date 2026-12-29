// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "RedrawSchedule.h"

#include <algorithm>
#include <cstdint>
#include <format>
#include <iterator>
#include <optional>
#include <string>

// What the overlay's main loop costs, for the -uistats log lines: one line every few seconds, and one
// whenever the state changes, so that each line is about a single state. Times are in nanoseconds and
// come from the caller.
class UiStats
{
public:
	enum class Window { Hidden, Minimized, Visible, Focused };
	enum class Dashboard { NoSteamVR, Closed, OtherTab, OurTab };

	struct State
	{
		Window window = Window::Hidden;
		Dashboard dashboard = Dashboard::NoSteamVR;
		bool operator==(const State&) const = default;
	};

	static constexpr uint64_t IntervalNs = 5'000'000'000;

	// Once per pass of the main loop, before its work. cpuCycles is the process's total so far, 0 if unknown.
	// Returns a line to log when one is due.
	std::optional<std::string> Loop(uint64_t now, uint64_t cpuCycles, State state)
	{
		std::optional<std::string> line;
		if (state != state_ || now - start_ >= IntervalNs)
			line = Flush(now, cpuCycles);
		if (!started_)
		{
			counts_ = {};
			start_ = now;
			startCycles_ = cpuCycles;
			started_ = true;
		}
		state_ = state;
		++counts_.loops;
		return line;
	}

	// Ends the interval early, for when no more passes follow. Returns its line, if it has one.
	std::optional<std::string> Flush(uint64_t now, uint64_t cpuCycles)
	{
		if (!started_ || now <= start_)
			return std::nullopt;
		started_ = false;
		return Line(now, cpuCycles);
	}

	// The work of a pass, without the wait for the next one that paces the loop.
	void PassDone(uint64_t spentNs) { counts_.pass.Add(spentNs); }

	// recordNs is recording and submitting the Vulkan commands.
	void Rendered(RedrawSchedule::Reason reason, uint64_t buildNs, uint64_t recordNs, uint64_t gpuWaitNs)
	{
		++counts_.rendered;
		++counts_.reasons[(int)reason];
		counts_.build.Add(buildNs);
		counts_.record.Add(recordNs);
		counts_.gpuWait.Add(gpuWaitNs);
	}

	// Copying the frame to the window and presenting it, which can block on the monitor. presented is
	// false if the swapchain was out of date.
	void CopiedToWindow(uint64_t spentNs, bool presented)
	{
		counts_.presented += presented;
		counts_.window.Add(spentNs);
	}

	void SentToSteamVR(uint64_t spentNs, bool accepted)
	{
		counts_.sent += accepted;
		counts_.steamVR.Add(spentNs);
	}

	// When a calibration tick started and how long it took. Only for ticks that did their work, not ones that returned because it was too early.
	void CalibrationTicked(uint64_t start, uint64_t spentNs)
	{
		counts_.tick.Add(spentNs);
		if (lastTick_)
			counts_.longestTickGap = (std::max)(counts_.longestTickGap, start - *lastTick_);
		lastTick_ = start;
	}

private:
	struct Spent
	{
		uint64_t total = 0, longest = 0, count = 0;
		void Add(uint64_t ns) { total += ns; longest = (std::max)(longest, ns); ++count; }
		std::string Text() const
		{
			return count == 0 ? "-" : std::format("{:.2f}/{:.2f} ms", total / 1e6 / count, longest / 1e6);
		}
	};

	struct Counts
	{
		uint64_t loops = 0, rendered = 0, presented = 0, sent = 0, longestTickGap = 0;
		uint64_t reasons[(int)RedrawSchedule::Reason::Count] = {};
		Spent pass, build, record, gpuWait, window, steamVR, tick;
	};

	std::string Line(uint64_t now, uint64_t cpuCycles) const
	{
		static constexpr const char* windows[] = { "hidden", "minimized", "visible", "focused" };
		static constexpr const char* dashboards[] = { "no SteamVR", "closed", "other tab", "our tab" };
		const double seconds = (now - start_) / 1e9;
		auto rate = [&](uint64_t count) { return count / seconds; };
		static constexpr const char* reasonNames[] = { "none", "shown", "input", "animation", "calibration", "refresh", "window" };
		static_assert(std::size(reasonNames) == (size_t)RedrawSchedule::Reason::Count);
		std::string reasons;
		for (size_t i = 0; i < std::size(reasonNames); ++i)
			if (counts_.reasons[i])
				reasons += std::format("{}{} {}", reasons.empty() ? "" : ", ", reasonNames[i], counts_.reasons[i]);
		return std::format("uistats: window {}, dashboard {}, {:.1f} s | per second: loops {:.1f}, rendered {:.1f}, "
			"presented {:.1f}, sent to SteamVR {:.1f}, CPU {} Mcycles | avg/max: whole pass {}, UI build {}, "
			"Vulkan record {}, GPU wait {}, window {}, SteamVR submit {}, calibration tick {} | "
			"calibration ticks {:.1f}/s, longest gap {} | frames drawn for: {}",
			windows[(int)state_.window], dashboards[(int)state_.dashboard], seconds, rate(counts_.loops),
			rate(counts_.rendered), rate(counts_.presented), rate(counts_.sent),
			startCycles_ != 0 && cpuCycles >= startCycles_ ? std::format("{:.1f}", (cpuCycles - startCycles_) / 1e6 / seconds) : "-",
			counts_.pass.Text(), counts_.build.Text(), counts_.record.Text(), counts_.gpuWait.Text(), counts_.window.Text(),
			counts_.steamVR.Text(), counts_.tick.Text(), rate(counts_.tick.count),
			counts_.longestTickGap ? std::format("{:.0f} ms", counts_.longestTickGap / 1e6) : "-",
			reasons.empty() ? "-" : reasons);
	}

	bool started_ = false;
	uint64_t start_ = 0, startCycles_ = 0;
	State state_;
	Counts counts_;
	std::optional<uint64_t> lastTick_;
};
