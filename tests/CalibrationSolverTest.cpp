// SPDX-License-Identifier: AGPL-3.0-only
// Characterization tests for SpaceSync's calibration solver (CalibrationSolver.cpp), on synthetic data
// with a known lighthouse-to-headset transform, tracker mount, latency and headset scale.
#include "CalibrationSolver.h"

#include <Dense>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <vector>

static int failures = 0;
static void expect(bool ok, const char* what, double got, double want, double tol)
{
	std::printf("%s %-44s got %12.6f want %12.6f (tol %g)\n", ok ? "ok  " : "FAIL", what, got, want, tol);
	if (!ok) ++failures;
}
static void near(const char* what, double got, double want, double tol) { expect(std::abs(got - want) <= tol, what, got, want, tol); }
static void below(const char* what, double got, double limit) { expect(got < limit, what, got, limit, 0); }

static Eigen::Matrix3d Euler(double zDeg, double yDeg, double xDeg)
{
	const double k = EIGEN_PI / 180.0;
	return (Eigen::AngleAxisd(zDeg * k, Eigen::Vector3d::UnitZ()) *
	        Eigen::AngleAxisd(yDeg * k, Eigen::Vector3d::UnitY()) *
	        Eigen::AngleAxisd(xDeg * k, Eigen::Vector3d::UnitX())).toRotationMatrix();
}
static double AngleDeg(const Eigen::Matrix3d& a, const Eigen::Matrix3d& b)
{
	return AngleFromRotationMatrix3(a * b.transpose()) * 180.0 / EIGEN_PI;
}

// The ground truth a calibration should recover. "Lighthouse space" is where the tracker on the head is
// reported; "headset space" is where the headset itself is reported.
struct Truth
{
	Eigen::Matrix3d rotation = Euler(35, -4, 3);           // lighthouse -> headset space
	Eigen::Vector3d translation{0.42, -0.07, 1.30};        // metres, in headset space
	Eigen::Matrix3d mountRot = Euler(10, 80, -5);          // tracker orientation relative to the headset
	Eigen::Vector3d mountOffset{0.0, 0.09, 0.11};          // tracker position in the headset's frame
	double hmdScale = 1.0;                                 // headset space reports distances this much too long
	double latency = 0.0;                                  // tracker poses arrive this many seconds late
	bool walk = false;                                     // move around the room (needed for scale)
	double turnRate = 0.0;                                 // degrees per second of steady turning, to face every way
	bool yawOnly = false;                                  // degenerate motion: turn around one axis only
	double rate = 45.0, seconds = 12.0;                    // a FAST calibration is 8 steps of 1.5 s
	double posNoise = 0.0005, rotNoiseDeg = 0.05;
};

// Headset pose in true headset space at time t: a look-around with tilt and roll, like the wizard asks for.
static void HeadAt(const Truth& truth, double t, Eigen::Matrix3d& rot, Eigen::Vector3d& pos)
{
	const double yaw = truth.turnRate * t + 70 * std::sin(0.9 * t), pitch = truth.yawOnly ? 0 : 35 * std::sin(1.7 * t + 0.4),
		roll = truth.yawOnly ? 0 : 25 * std::sin(1.3 * t + 1.1);
	rot = Euler(yaw, pitch, roll);
	pos = Eigen::Vector3d(0.1 * std::sin(0.7 * t), 1.65 + 0.05 * std::sin(1.1 * t), 0.1 * std::cos(0.5 * t));
	if (truth.walk) pos += Eigen::Vector3d(0.9 * std::sin(0.35 * t), 0, 0.7 * std::sin(0.5 * t + 0.3));
}

static std::vector<Sample> Generate(const Truth& truth, unsigned seed = 1)
{
	std::mt19937 rng(seed);
	std::normal_distribution<double> unit(0.0, 1.0);
	// The return type matters: deduced, it is an Eigen expression that refers to the dead temporary.
	auto jitter = [&](double sigma) -> Eigen::Vector3d { return Eigen::Vector3d(unit(rng), unit(rng), unit(rng)) * sigma; };
	auto jitterRot = [&](double sigmaDeg) {
		Eigen::Vector3d v = jitter(sigmaDeg * EIGEN_PI / 180.0);
		return v.norm() < 1e-12 ? Eigen::Matrix3d::Identity() : Eigen::AngleAxisd(v.norm(), v.normalized()).toRotationMatrix();
	};

	std::vector<Sample> samples;
	for (int i = 0; i < int(truth.rate * truth.seconds); ++i)
	{
		const double t = i / truth.rate;
		Eigen::Matrix3d headRot, trackerHeadRot;
		Eigen::Vector3d headPos, trackerHeadPos;
		HeadAt(truth, t, headRot, headPos);
		HeadAt(truth, t - truth.latency, trackerHeadRot, trackerHeadPos);

		// Tracker in true headset space, then mapped back into lighthouse space.
		const Eigen::Matrix3d trackerRot = trackerHeadRot * truth.mountRot;
		const Eigen::Vector3d trackerPos = trackerHeadPos + trackerHeadRot * truth.mountOffset;
		Sample s;
		s.valid = true;
		s.time = t;
		s.ref.rot = jitterRot(truth.rotNoiseDeg) * headRot;
		s.ref.trans = truth.hmdScale * headPos + jitter(truth.posNoise);
		s.target.rot = jitterRot(truth.rotNoiseDeg) * truth.rotation.transpose() * trackerRot;
		s.target.trans = truth.rotation.transpose() * (trackerPos - truth.translation) + jitter(truth.posNoise);
		samples.push_back(s);
	}
	return samples;
}

struct Result
{
	double tauRot = 0, tauPos = 0, hmdScale = 1, rmsError = 0;
	Eigen::Matrix3d rotation, mountRot;
	Eigen::Vector3d translation, offset;
};

static Result Solve(const std::vector<Sample>& samples)
{
	const SolveResult solved = SolveCalibration(samples, SolveInputs());
	Result r;
	r.tauRot = solved.tauRot;
	r.tauPos = solved.tauPos;
	r.hmdScale = solved.headsetScale;
	r.rmsError = solved.rmsError;
	r.rotation = RotationFromEuler(solved.rotation);
	r.translation = solved.translation * 0.01;
	// The solve reports the headset relative to the tracker; the truth is the other way round.
	const Eigen::Quaterniond mount(solved.mountRotation(0), solved.mountRotation(1), solved.mountRotation(2), solved.mountRotation(3));
	r.mountRot = mount.toRotationMatrix().transpose();
	r.offset = -(r.mountRot * solved.mountTranslation);
	return r;
}

struct Tolerance
{
	double rotDeg, transMm, offsetMm, rmsMm, tauMs, scale;
};
// Noisy input (0.5 mm, 0.05 deg per pose): measured errors are up to 0.02 deg, 0.5 mm, 0.3 mm, 1.8 mm RMS, 3 ms
// (from the headset scale bias below, otherwise 1.3 ms) and 0.0003; these bounds leave some headroom over that.
static const Tolerance Noisy = { 0.03, 1.0, 0.6, 2.5, 3.5, 0.0006 };

static void CheckRecovers(const char* name, const Truth& truth, const Tolerance& tol)
{
	std::printf("\n== %s\n", name);
	const Result r = Solve(Generate(truth));
	near("rotation error (deg)", AngleDeg(r.rotation, truth.rotation), 0.0, tol.rotDeg);
	near("translation error (mm)", (r.translation - truth.translation).norm() * 1000, 0.0, tol.transMm);
	near("mount offset error (mm)", (r.offset - truth.mountOffset).norm() * 1000, 0.0, tol.offsetMm);
	near("mount rotation error (deg)", AngleDeg(r.mountRot, truth.mountRot), 0.0, tol.rotDeg);
	below("residual RMS (mm)", r.rmsError * 1000, tol.rmsMm);
	near("rotation latency (ms)", r.tauRot * 1000, truth.latency * 1000, tol.tauMs);
	near("position latency (ms)", r.tauPos * 1000, truth.latency * 1000, tol.tauMs);
	if (truth.walk) near("headset scale", r.hmdScale, truth.hmdScale, tol.scale);
}

int main()
{
	// Without noise or latency the solver must be exact: this pins the math, not its robustness.
	Truth exact;
	exact.posNoise = exact.rotNoiseDeg = 0.0;
	exact.walk = true;
	// Rotation goes through euler degrees (CalibrateRotation's return), which costs a few 1e-6 deg.
	CheckRecovers("noise-free, walking", exact, { 1e-4, 1e-4, 1e-4, 1e-4, 0.5, 1e-6 });

	// Known behaviour, pinned so a change shows up: CalibrationTick estimates the time offsets before it fits
	// the headset scale. An unmodelled scale correlates with walking velocity, so the position-latency search
	// absorbs part of it as a time shift (about 2.6 ms for 1.2%), which then leaks into translation and scale.
	std::printf("\n== headset scale biases position latency (time offsets are estimated before scale)\n");
	{
		Truth t = exact;
		t.hmdScale = 1.012;
		const Result r = Solve(Generate(t));
		near("rotation latency unaffected (ms)", r.tauRot * 1000, 0.0, 0.5);
		expect(r.tauPos * 1000 > 1.5 && r.tauPos * 1000 < 4.0, "position latency biased 1.5..4 ms", r.tauPos * 1000, 2.6, 0);
		near("headset scale still within 0.02%", r.hmdScale, t.hmdScale, 0.0002);
		near("translation error still under 0.5 mm", (r.translation - t.translation).norm() * 1000, 0.0, 0.5);
	}

	Truth still;
	CheckRecovers("standing, no latency", still, Noisy);

	Truth late;
	late.latency = 0.030;
	CheckRecovers("standing, 30 ms tracker latency", late, Noisy);

	Truth walking;
	walking.walk = true;
	walking.hmdScale = 1.012;
	walking.latency = 0.020;
	CheckRecovers("walking, 1.2% headset scale, 20 ms latency", walking, Noisy);

	Truth slow = walking;
	slow.rate = 16.0; // what real sessions get: the overlay samples at most every 50 ms
	slow.seconds = 24.0;
	CheckRecovers("walking, at the overlay's real sample rate", slow, Noisy);

	std::printf("\n== sample pairs half a turn apart don't get opposite rotation axes\n");
	{
		Truth t;
		t.walk = true;
		t.turnRate = 30.0;
		t.rotNoiseDeg = 1.0;
		const auto samples = Generate(t);
		int pairs = 0, flipped = 0;
		for (size_t i = 0; i < samples.size(); ++i)
			for (size_t j = 0; j < i; ++j)
			{
				const DSample d = DeltaRotationSamples(samples[i], samples[j]);
				if (!d.valid) continue;
				++pairs;
				if (d.ref.dot(t.rotation * d.target) < 0) ++flipped;
			}
		expect(pairs > 10000, "enough pairs left", pairs, 10000, 0);
		near("flipped pairs", flipped, 0, 0);
		t.rotNoiseDeg = Truth().rotNoiseDeg;
		Tolerance tol = Noisy;
		tol.tauMs = 0.5; // flipped pairs used to throw the latency search off by 1 ms here
		CheckRecovers("turning all the way round", t, tol);
	}

	std::printf("\n== headset scale carried over when it can't be fitted\n");
	{
		SolveInputs in;
		in.trackerModelScale = 0.9969;
		in.carriedHeadsetScale = 1.01;
		near("standing: carried scale times tracker scale", SolveCalibration(Generate(still), in).headsetScale, 1.01 * 0.9969, 1e-12);
		near("walking: fitted scale wins", SolveCalibration(Generate(walking), in).headsetScale, walking.hmdScale, Noisy.scale);
	}

	std::printf("\n== a stored refined mount is kept only when the new measurement is close\n");
	{
		const auto samples = Generate(still);
		const SolveResult fresh = SolveCalibration(samples, SolveInputs());
		SolveInputs in;
		in.mountWasRefined = true;
		in.storedMountRotation = fresh.mountRotation;
		in.storedMountTranslation = fresh.mountTranslation + Eigen::Vector3d(0.02, 0, 0);
		SolveResult r = SolveCalibration(samples, in);
		expect(r.mountRefined && r.mountTranslation == in.storedMountTranslation, "2 cm away: stored mount kept", r.mountRefined, 1, 0);
		in.storedMountTranslation = fresh.mountTranslation + Eigen::Vector3d(0.04, 0, 0);
		r = SolveCalibration(samples, in);
		expect(!r.mountRefined && r.mountTranslation == fresh.mountTranslation, "4 cm away: new mount used", r.mountRefined, 0, 0);
	}

	std::printf("\n== without a head tracker the result is levelled towards the saved up\n");
	{
		// Lighthouse and headset space both level, so their true relation is a pure yaw.
		Truth t;
		t.rotation = Euler(0, 35, 0);
		t.walk = true;
		t.rotNoiseDeg = 1.0; // a noisy hand-held device: the measured tilt is worth little
		const auto samples = Generate(t);
		SolveInputs in;
		auto tiltDeg = [](const SolveResult& r) {
			return AngleBetween(RotationFromEuler(r.rotation).transpose() * Eigen::Vector3d::UnitY(), Eigen::Vector3d::UnitY()) * 180.0 / EIGEN_PI;
		};
		const double measured = tiltDeg(SolveCalibration(samples, in));
		in.noHeadTracker = true;
		in.savedUpSigma = 1e-6; // all but certain of the saved up
		const SolveResult levelled = SolveCalibration(samples, in);
		near("tilt gone when the saved up is certain (deg)", tiltDeg(levelled), 0.0, 0.001);
		expect(measured > 0.001, "there was tilt to remove (deg)", measured, 0.001, 0);
		near("yaw still found (deg)", AngleDeg(RotationFromEuler(levelled.rotation), t.rotation), 0.0, 0.5);
		in.savedUp = Euler(0, 0, 2) * Eigen::Vector3d::UnitY();
		near("follows a saved up that is 2 deg off", tiltDeg(SolveCalibration(samples, in)), 2.0, 0.001);
	}

	std::printf("\n== a result that doesn't fit is rejected\n");
	{
		Truth t;
		t.posNoise = 0.2;
		const SolveResult r = SolveCalibration(Generate(t), SolveInputs());
		expect(!r.ok && r.rmsError > MaxResidualError, "20 cm of noise", r.rmsError, MaxResidualError, 0);
	}
	{
		SolveResult r;
		r.tauRot = 0.01;
		near("no position latency: rotation's is used", r.PositionLatency(), 0.01, 0);
		r.tauPos = 0.02;
		near("position latency: used", r.PositionLatency(), 0.02, 0);
	}

	std::printf("\n== scale is only fitted from enough walking, and only within range\n");
	{
		Truth t; // standing: about 0.1 m of spread, needs 0.5 m
		t.hmdScale = 1.012;
		const auto samples = Generate(t);
		near("standing: scale not measured", EstimateHmdSpaceScale(samples, t.rotation, 1.0), 0.0, 0.0);
	}
	{
		Truth t;
		t.walk = true;
		t.hmdScale = 1.05; // outside 0.97..1.03
		const auto samples = Generate(t);
		near("out of range: scale rejected", EstimateHmdSpaceScale(samples, t.rotation, 1.0), 0.0, 0.0);
	}

	std::printf("\n== rotation variety gate (CalibrationTick retries below AxisVarianceThreshold)\n");
	{
		Truth varied, flat;
		flat.yawOnly = true;
		const double v = SecondAxisVariance(Generate(varied)), f = SecondAxisVariance(Generate(flat));
		expect(v > AxisVarianceThreshold, "look-around passes", v, AxisVarianceThreshold, 0);
		expect(f < AxisVarianceThreshold, "yaw-only is rejected", f, AxisVarianceThreshold, 0);
	}

	std::printf("\n== sample checks before the solve (CheckSamples)\n");
	{
		using Verdict = SampleCheck::Verdict;
		Truth flat;
		flat.yawOnly = true;
		const auto varied = Generate(still), uniform = Generate(flat);

		std::vector<Sample> few(varied.begin(), varied.begin() + 39);
		int retries = 3;
		SampleCheck c = CheckSamples(few, retries);
		expect(c.verdict == Verdict::TooFewSamples && few.size() == 39 && retries == 3,
			"39 samples: too few, nothing changed", int(c.verdict), int(Verdict::TooFewSamples), 0);
		few.assign(uniform.begin(), uniform.begin() + 40);
		retries = 0;
		c = CheckSamples(few, retries);
		expect(c.verdict == Verdict::Retry, "40 samples: enough to be checked", int(c.verdict), int(Verdict::Retry), 0);

		std::vector<Sample> s = varied;
		retries = 3;
		c = CheckSamples(s, retries);
		expect(c.verdict == Verdict::Solve && s.size() == varied.size() && retries == 0, "varied: solve, retries reset",
			int(c.verdict), int(Verdict::Solve), 0);
		expect(c.axisVariance == SecondAxisVariance(s), "variance reported", c.axisVariance, SecondAxisVariance(s), 0);

		s.assign(uniform.begin(), uniform.begin() + 100);
		retries = 0;
		c = CheckSamples(s, retries);
		expect(c.verdict == Verdict::Retry && retries == 1, "uniform: retry", int(c.verdict), int(Verdict::Retry), 0);
		expect(c.dropped == 25 && s.size() == 75 && s.front().time == uniform[25].time, "oldest quarter dropped",
			double(c.dropped), 25, 0);
		s.insert(s.end(), varied.begin(), varied.end());
		c = CheckSamples(s, retries);
		expect(c.verdict == Verdict::Solve && retries == 0, "varied movement after a retry: solve, retries reset",
			int(c.verdict), int(Verdict::Solve), 0);

		s.assign(uniform.begin(), uniform.begin() + 100);
		retries = 9;
		c = CheckSamples(s, retries);
		expect(c.verdict == Verdict::TooUniform && retries == 10 && s.size() == 100 && c.dropped == 0,
			"10th uniform check in a row: give up, nothing dropped", int(c.verdict), int(Verdict::TooUniform), 0);
	}

	// Known behaviour, documented here. CalibrationTick doesn't restart the sequence clock on a retry, so it
	// checks again on its next tick, with one new sample and a quarter fewer old ones. At the overlay's real rate
	// (one sample per tick, about 16 Hz) the user gets about half a second, not more sampling. FAST and SLOW
	// (12 and 24 s) shrink below 40 samples first and say "Not enough samples"; only VERY_SLOW (36 s) lasts the
	// 10 checks and says "Not enough rotation variety".
	// This is a simulation: the loop below plays CalibrationTick's part. It pins what CheckSamples does on that
	// schedule, not the schedule itself, which CalibrationTick decides and no test covers.
	std::printf("\n== a uniform run at the real sample rate, ticks simulated (retries come one tick apart)\n");
	struct Speed { double seconds; SampleCheck::Verdict ends; int retries; };
	for (const Speed speed : { Speed{ 12.0, SampleCheck::Verdict::TooFewSamples, 6 },
	                           Speed{ 24.0, SampleCheck::Verdict::TooFewSamples, 9 },
	                           Speed{ 36.0, SampleCheck::Verdict::TooUniform, 10 } })
	{
		const double seconds = speed.seconds;
		Truth flat;
		flat.yawOnly = true;
		flat.rate = 16.0;
		flat.seconds = seconds + 5.0;
		const auto all = Generate(flat);
		const size_t first = size_t(flat.rate * seconds);
		std::vector<Sample> s(all.begin(), all.begin() + first);
		size_t next = first;
		int retries = 0, ticks = 0;
		SampleCheck c = CheckSamples(s, retries);
		while (c.verdict == SampleCheck::Verdict::Retry && next < all.size())
		{
			s.push_back(all[next++]);
			++ticks;
			c = CheckSamples(s, retries);
		}
		char what[64];
		std::snprintf(what, sizeof what, "%.0f s: ends as %s", seconds,
			speed.ends == SampleCheck::Verdict::TooUniform ? "too uniform" : "too few samples");
		expect(c.verdict == speed.ends, what, int(c.verdict), int(speed.ends), 0);
		std::snprintf(what, sizeof what, "%.0f s: uniform checks", seconds);
		near(what, retries, speed.retries, 0);
		// One new sample per retry, and none after giving up.
		std::snprintf(what, sizeof what, "%.0f s: extra samples taken", seconds);
		near(what, ticks, c.verdict == SampleCheck::Verdict::TooUniform ? retries - 1 : retries, 0);
	}

	std::printf("\n== tracker model scales (ModelScales)\n");
	{
		near("\"Tundra Tracker\" (as recorded)", TrackerModelScale("Tundra Tracker"), 0.9969, 0);
		near("\"VIVE Tracker 3.0 MV\"", TrackerModelScale("VIVE Tracker 3.0 MV"), 1.0034, 0);
		near("\"Vive Tracker MV\"", TrackerModelScale("Vive Tracker MV"), 1.00585, 0);
		near("case ignored, pattern anywhere", TrackerModelScale("XX TUNDRA TRACKER v2"), 0.9969, 0);
		near("\"VIVE Tracker Pro MV\": no match", TrackerModelScale("VIVE Tracker Pro MV"), 0.0, 0);
		near("\"Knuckles Right\": no match", TrackerModelScale("Knuckles Right"), 0.0, 0);
		near("empty: no match", TrackerModelScale(""), 0.0, 0);

		// Calibrated with a Tundra: other Tundras and unknown models get the calibrated scale, a Vive Tracker 3.0
		// gets it corrected by the ratio of the two model scales.
		near("same model as the calibrated tracker", DeviceScale(1.002, 0.9969, 0.9969), 1.002, 1e-15);
		near("unknown model", DeviceScale(1.002, 0.0, 0.9969), 1.002, 1e-15);
		near("other known model", DeviceScale(1.002, 1.0034, 0.9969), 1.002 * 1.0034 / 0.9969, 1e-15);
		// An unknown calibrated tracker is stored as 1 (SolveInputs, Configuration.cpp), never 0.
		near("calibrated with an unknown model, known device", DeviceScale(1.002, 0.9969, 1.0), 1.002 * 0.9969, 1e-15);
	}

	std::printf("\n%s (%d failure%s)\n", failures ? "FAILED" : "PASSED", failures, failures == 1 ? "" : "s");
	return failures ? 1 : 0;
}
