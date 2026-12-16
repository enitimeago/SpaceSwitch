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

	// Solve inputs besides the samples.
	double sequenceStart = 0.0;             // same clock as Sample::time
	double sequenceSeconds = 0.0;           // the solve is first tried this long after sequenceStart
	bool noHeadTracker = false;
	double trackerModelScale = 1.0;
	double carriedHeadsetScale = 1.0;       // absolute; used when no scale can be fitted
	bool savedUpValid = false;              // whether `savedUp` comes from tilt history or is the default
	Eigen::Vector3d savedUp = Eigen::Vector3d::UnitY();
	double savedUpSigma = 0.0;              // radians
	bool mountWasRefined = false;           // a stored mount offset may be kept instead of the new one
	Eigen::Vector4d storedMountRotation{ 1, 0, 0, 0 };   // w, x, y, z
	Eigen::Vector3d storedMountTranslation = Eigen::Vector3d::Zero();

	// Every valid sample in order, unshifted and unscaled, including those a "too uniform" retry dropped.
	std::vector<Sample> samples;

	// What the recording build made of them. Only the outcome and `droppedSamples` are meaningful
	// unless the solve ran (Finished or QualityTooLow); the mount only when Finished.
	Outcome outcome = Outcome::TrackingLost;
	size_t droppedSamples = 0;              // taken off the front by retries before the solve
	double tauRot = 0.0, tauPos = 0.0;
	double headsetScale = 1.0;
	Eigen::Vector3d rotation = Eigen::Vector3d::Zero();      // euler degrees, z y x
	Eigen::Vector3d translation = Eigen::Vector3d::Zero();   // centimetres
	double rmsError = 0.0;                                   // metres
	bool mountRefined = false;                               // the stored mount was kept
	Eigen::Vector4d mountRotation{ 1, 0, 0, 0 };
	Eigen::Vector3d mountTranslation = Eigen::Vector3d::Zero();
};

// Text, one field or sample per line. Numbers round-trip exactly, whatever the locale.
void WriteRecording(std::ostream &out, const CalibrationRecording &recording);
// False, with a reason in `error`, for anything but a complete recording of this format version.
bool ReadRecording(std::istream &in, CalibrationRecording &recording, std::string &error);

// Writes a new file named after the local time, never replacing one. Returns its path, or an empty path on failure.
std::filesystem::path SaveRecording(const std::filesystem::path &directory, const CalibrationRecording &recording);
