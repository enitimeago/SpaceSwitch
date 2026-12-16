// SPDX-License-Identifier: AGPL-3.0-only
//
// A recorded calibration session: the raw samples, everything else the solve reads, and what it produced,
// so later versions of the solver can be compared on real data. See docs/calibration-recordings.md.
// Holds no device serials. Depends on Eigen only, like the solver.

#pragma once

#include "CalibrationSolver.h"

#include <filesystem>
#include <iosfwd>
#include <string>
#include <vector>

struct CalibrationRecording
{
	// Bump when the format changes; readers reject other versions.
	static constexpr int FormatVersion = 1;

	enum class Outcome
	{
		Finished,
		QualityTooLow,       // the residual was too high
		TooFewSamples,
		TooUniform,          // gave up after repeated rotation variety failures
		TrackingLost,
	};

	std::string appVersion;
	std::string headsetModel, trackerModel;

	double sequenceStart = 0.0;             // same clock as Sample::time
	double sequenceSeconds = 0.0;           // the solve is first tried this long after sequenceStart
	SolveInputs inputs;

	// Every valid sample in order, unshifted and unscaled, including those a "too uniform" retry dropped.
	std::vector<Sample> samples;

	Outcome outcome = Outcome::TrackingLost;
	size_t droppedSamples = 0;              // taken off the front by retries before the solve
	// What the recording build made of them, if the solve ran (Finished or QualityTooLow). `ok` is true
	// when Finished; `spot` is not stored.
	SolveResult result;
};

// Text, one field or sample per line. Numbers round-trip exactly, whatever the locale.
void WriteRecording(std::ostream &out, const CalibrationRecording &recording);
// False, with a reason in `error`, for anything but a complete recording of this format version.
bool ReadRecording(std::istream &in, CalibrationRecording &recording, std::string &error);

// Writes a new file named after the local time, never replacing one. Returns its path, or an empty path on failure.
std::filesystem::path SaveRecording(const std::filesystem::path &directory, const CalibrationRecording &recording);
