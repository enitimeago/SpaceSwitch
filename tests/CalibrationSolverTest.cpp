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
	bool yawOnly = false;                                  // degenerate motion: turn around one axis only
	double rate = 45.0, seconds = 12.0;                    // a FAST calibration is 8 steps of 1.5 s
	double posNoise = 0.0005, rotNoiseDeg = 0.05;
};

// Headset pose in true headset space at time t: a look-around with tilt and roll, like the wizard asks for.
static void HeadAt(const Truth& truth, double t, Eigen::Matrix3d& rot, Eigen::Vector3d& pos)
{
	const double yaw = 70 * std::sin(0.9 * t), pitch = truth.yawOnly ? 0 : 35 * std::sin(1.7 * t + 0.4),
		roll = truth.yawOnly ? 0 : 25 * std::sin(1.3 * t + 1.1);
	rot = Euler(yaw, pitch, roll);
	pos = Eigen::Vector3d(0.1 * std::sin(0.7 * t), 1.65 + 0.05 * std::sin(1.1 * t), 0.1 * std::cos(0.5 * t));
	if (truth.walk) pos += Eigen::Vector3d(0.9 * std::sin(0.35 * t), 0, 0.7 * std::sin(0.5 * t + 0.3));
}

static std::vector<Sample> Generate(const Truth& truth, unsigned seed = 1)
{
	std::mt19937 rng(seed);
	std::normal_distribution<double> unit(0.0, 1.0);
	auto jitter = [&](double sigma) { return Eigen::Vector3d(unit(rng), unit(rng), unit(rng)) * sigma; };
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
	Eigen::Matrix3d rotation;
	Eigen::Vector3d translation, offset;
};

// The solver steps of CalibrationTick, in its order, without the wizard, profile and OpenVR around them.
static Result Solve(std::vector<Sample> samples)
{
	Result r;
	EstimateTimeOffsets(samples, r.tauRot, r.tauPos);
	if (r.tauRot != 0.0 || r.tauPos != 0.0)
	{
		std::vector<Eigen::Vector3d> omega, velocity;
		TargetRates(samples, omega, velocity);
		samples = ShiftTargets(samples, omega, velocity, r.tauRot, r.tauPos);
	}
	Eigen::Vector3d euler = CalibrateRotation(samples);
	r.rotation = Euler(euler(0), euler(1), euler(2));
	const double fitted = EstimateHmdSpaceScale(samples, r.rotation, 1.0);
	if (fitted > 0.0) r.hmdScale = fitted;
	for (auto& s : samples) s.ref.trans /= r.hmdScale;
	r.translation = CalibrateTranslation(samples, r.rotation, 1.0) * 0.01;
	r.offset = ComputeRefToTargetOffset(samples, r.rotation, r.translation, 1.0);
	r.rmsError = RetargetingErrorRMS(samples, r.offset, r.rotation, r.translation, 1.0);
	return r;
}

struct Tolerance
{
	double rotDeg, transMm, offsetMm, rmsMm, tauMs, scale;
};
// Noisy input (0.5 mm, 0.05 deg per pose): measured errors are about 0.06 deg, 2.5 mm, 3.5 mm, 1.5-2 mm RMS
// and up to 3 ms; these bounds leave headroom over that without hiding a regression.
static const Tolerance Noisy = { 0.1, 4.0, 5.0, 3.0, 4.0, 0.001 };

static void CheckRecovers(const char* name, const Truth& truth, const Tolerance& tol)
{
	std::printf("\n== %s\n", name);
	const Result r = Solve(Generate(truth));
	near("rotation error (deg)", AngleDeg(r.rotation, truth.rotation), 0.0, tol.rotDeg);
	near("translation error (mm)", (r.translation - truth.translation).norm() * 1000, 0.0, tol.transMm);
	near("mount offset error (mm)", (r.offset - truth.mountOffset).norm() * 1000, 0.0, tol.offsetMm);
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

	std::printf("\n%s (%d failure%s)\n", failures ? "FAILED" : "PASSED", failures, failures == 1 ? "" : "s");
	return failures ? 1 : 0;
}
