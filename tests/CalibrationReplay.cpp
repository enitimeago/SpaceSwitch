// SPDX-License-Identifier: AGPL-3.0-only
// Runs recorded calibrations (docs/calibration-recordings.md) through the current solver and compares the
// result with what the recording build got. Exits with 1 if any differs, or can't be read.
#include "CalibrationRecording.h"

#include <Dense>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <string>

static bool same = true;

static void Compare(const char* what, double recorded, double now, double tolerance)
{
	const double diff = now - recorded;
	const bool ok = std::abs(diff) <= tolerance; // also false for NaN
	std::printf("  %s %-26s %14.6f -> %14.6f  (%+.3g)\n", ok ? "same" : "DIFF", what, recorded, now, diff);
	same = same && ok;
}

static double AngleDeg(const Eigen::Vector4d& a, const Eigen::Vector4d& b)
{
	return Eigen::Quaterniond(a(0), a(1), a(2), a(3)).angularDistance(Eigen::Quaterniond(b(0), b(1), b(2), b(3))) * 180.0 / EIGEN_PI;
}

static void Replay(const char* path)
{
	std::printf("%s\n", path);
	std::ifstream in(path, std::ios::binary);
	CalibrationRecording r;
	std::string error;
	if (!ReadRecording(in, r, error))
	{
		std::printf("  can't read it: %s\n", error.c_str());
		same = false;
		return;
	}
	using Outcome = CalibrationRecording::Outcome;
	if (r.outcome != Outcome::Finished && r.outcome != Outcome::QualityTooLow)
	{
		std::printf("  skipped: this calibration failed before the solve\n");
		return;
	}

	const std::vector<Sample> samples(r.samples.begin() + r.droppedSamples, r.samples.end());
	std::vector<Sample> checked = samples;
	int retries = 0;
	if (CheckSamples(checked, retries).verdict != SampleCheck::Verdict::Solve)
	{
		std::printf("  DIFF would now be rejected before the solve (%zu samples, axis variance %.5f)\n", samples.size(), SecondAxisVariance(samples));
		same = false;
		return;
	}

	const SolveResult now = SolveCalibration(samples, r.inputs);
	const SolveResult& then = r.result;
	Compare("accepted", then.ok, now.ok, 0);
	Compare("rotation latency (ms)", then.tauRot * 1000, now.tauRot * 1000, 1e-4);
	Compare("position latency (ms)", then.tauPos * 1000, now.tauPos * 1000, 1e-4);
	Compare("headset scale", then.headsetScale, now.headsetScale, 1e-8);
	Compare("rotation change (deg)", 0, AngleFromRotationMatrix3(RotationFromEuler(now.rotation) * RotationFromEuler(then.rotation).transpose()) * 180.0 / EIGEN_PI, 1e-5);
	Compare("translation change (mm)", 0, (now.translation - then.translation).norm() * 10, 1e-4);
	Compare("residual RMS (mm)", then.rmsError * 1000, now.rmsError * 1000, 1e-4);
	if (then.ok && now.ok)
	{
		Compare("stored mount kept", then.mountRefined, now.mountRefined, 0);
		Compare("mount rotation change (deg)", 0, AngleDeg(then.mountRotation, now.mountRotation), 1e-5);
		Compare("mount offset change (mm)", 0, (now.mountTranslation - then.mountTranslation).norm() * 1000, 1e-4);
	}
}

int main(int argc, char** argv)
{
	if (argc < 2)
	{
		std::printf("usage: calibration_replay <recording>...\n");
		return 2;
	}
	SolverLog = [](const std::string& msg) { std::printf("  | %s", msg.c_str()); };
	for (int i = 1; i < argc; ++i) Replay(argv[i]);
	std::printf("\n%s\n", same ? "All the same." : "Something differs.");
	return same ? 0 : 1;
}
