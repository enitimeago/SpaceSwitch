// SPDX-License-Identifier: AGPL-3.0-only
// Characterization tests for SpaceSync's driver math, which SpaceSwitch vendors byte for byte
// (docs/upstream-porting.md): PoseMath.h, KalmanFilter.{h,cpp}, OneEuroFilter.h, LatencyPredictor.h,
// AlignmentEstimator.h and the parts of StayAligned.h below its Aligner (which driver_pose_path_test
// covers through the provider). Each test feeds synthetic motion with a known answer and checks what
// comes out, so a port that changes behaviour shows up here before it shows up in a headset.
#include "AlignmentEstimator.h"
#include "KalmanFilter.h"
#include "LatencyPredictor.h"
#include "OneEuroFilter.h"
#include "PoseMath.h"
#include "StayAligned.h"

#include <cmath>
#include <cstdio>
#include <memory>
#include <random>

static int failures = 0;
static void section(const char* name) { std::printf("\n== %s\n", name); }
static void expect(bool ok, const char* what)
{
	std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
	if (!ok) ++failures;
}
static void report(bool ok, const char* what, double got, double want, double tol)
{
	std::printf("%s %-58s got %12.6f want %12.6f (tol %g)\n", ok ? "ok  " : "FAIL", what, got, want, tol);
	if (!ok) ++failures;
}
static void near(const char* what, double got, double want, double tol) { report(std::fabs(got - want) <= tol, what, got, want, tol); }
static void below(const char* what, double got, double limit) { report(got < limit, what, got, limit, 0); }
static void above(const char* what, double got, double limit) { report(got > limit, what, got, limit, 0); }

// Keeps a NaN, where std::max would drop it and let a broken run pass.
static double Worse(double a, double b) { return a >= b || std::isnan(a) ? a : b; }
static double Deg(double rad) { return rad * 180.0 / POSE_PI; }
static double Rad(double deg) { return deg * POSE_PI / 180.0; }

static vr::HmdQuaternion_t AxisAngle(double x, double y, double z, double rad)
{
	double n = std::sqrt(x * x + y * y + z * z), s = std::sin(rad * 0.5) / n;
	return { std::cos(rad * 0.5), x * s, y * s, z * s };
}
// Yaw about +Y, then pitch about the head's X, then roll about its Z.
static vr::HmdQuaternion_t Euler(double yawDeg, double pitchDeg, double rollDeg)
{
	return quaternionNormalize(AxisAngle(0, 1, 0, Rad(yawDeg)) * AxisAngle(1, 0, 0, Rad(pitchDeg)) * AxisAngle(0, 0, 1, Rad(rollDeg)));
}
static double AngleBetweenDeg(const vr::HmdQuaternion_t& a, const vr::HmdQuaternion_t& b) { return Deg(quaternionAngleRad(a * quaternionConjugate(b))); }
static double DistanceMm(const vr::HmdVector3d_t& a, const vr::HmdVector3d_t& b) { return vecNorm(vecSub(a, b)) * 1000.0; }

// --- PoseMath.h ---

static void TestPoseMath()
{
	section("PoseMath: quaternions and vectors");

	double x[3] = { 1, 0, 0 };
	vr::HmdVector3d_t r = quaternionRotateVector(AxisAngle(0, 1, 0, Rad(90)), x);
	below("90 deg about +Y takes +X to -Z (mm)", DistanceMm(r, { 0, 0, -1 }), 1e-9);

	near("yaw of a pure yaw", quaternionYawDeg(quaternionFromYaw(Rad(37))), 37, 1e-9);
	near("yaw ignores pitch and roll", quaternionYawDeg(Euler(-120, 40, -25)), -120, 1e-9);
	near("yaw at the wrap", quaternionYawDeg(quaternionFromYaw(Rad(179.5))), 179.5, 1e-9);
	near("projecting yaw and pitch to yaw keeps the yaw", quaternionYawDeg(quaternionProjectYaw(Euler(65, -30, 0))), 65, 1e-9);
	// With roll as well, it keeps the twist about +Y, which is not the heading. The provider only
	// projects relations between two poses of one head, which are close to yaw-only.
	near("with roll it is the twist about +Y instead", quaternionYawDeg(quaternionProjectYaw(Euler(65, -30, 15))), 69.040677, 1e-6);
	vr::HmdQuaternion_t p = quaternionProjectYaw(Euler(65, -30, 15));
	near("projecting to yaw leaves a unit yaw-only quaternion", std::fabs(p.x) + std::fabs(p.z) + std::fabs(p.w * p.w + p.y * p.y - 1), 0, 1e-12);
	vr::HmdQuaternion_t flat = quaternionProjectYaw(AxisAngle(1, 0, 0, Rad(180)));
	expect(flat.w == 1 && flat.x == 0 && flat.y == 0 && flat.z == 0, "projecting a yaw-free half turn gives identity");

	near("wrapDeg(190)", wrapDeg(190), -170, 1e-12);
	near("wrapDeg(-540) stops at -180", wrapDeg(-540), -180, 1e-12);
	near("wrapRad(3.5 pi)", wrapRad(3.5 * POSE_PI), -0.5 * POSE_PI, 1e-12);

	vr::HmdQuaternion_t q = Euler(30, 20, -10);
	vr::HmdVector3d_t v = quaternionToRotationVector(q);
	near("rotation vector round trip (deg)", AngleBetweenDeg(quaternionFromRotationVector(v), q), 0, 1e-9);
	vr::HmdQuaternion_t neg = { -q.w, -q.x, -q.y, -q.z };
	below("-q gives the same rotation vector (mm)", DistanceMm(quaternionToRotationVector(neg), v), 1e-9);
	near("angle of a 200 deg turn is the short way round", Deg(quaternionAngleRad(AxisAngle(0, 0, 1, Rad(200)))), 160, 1e-9);

	double omega[3] = { 0.4, -1.2, 2.0 };
	vr::HmdQuaternion_t prev = Euler(10, 5, 0), cur = quaternionFromAngularVelocity(omega, 0.01) * prev;
	vr::HmdVector3d_t w = quaternionAngularVelocity(cur, prev, 0.01);
	below("angular velocity round trip (rad/s x 1000)", DistanceMm(w, vecFromArray(omega)), 1e-6);
	below("angular velocity of no time is zero", vecNorm(quaternionAngularVelocity(cur, prev, 0.0)), 1e-15);

	Mat3 m = Mat3::fromQuaternion(q);
	double probe[3] = { 0.3, -0.7, 1.1 };
	below("Mat3 rotates like the quaternion (mm)", DistanceMm(m.mul(vecFromArray(probe)), quaternionRotateVector(q, probe)), 1e-9);
	below("its transpose rotates back (mm)", DistanceMm(m.mulTransposed(m.mul(vecFromArray(probe))), vecFromArray(probe)), 1e-9);
	near("quaternion from matrix round trip (deg)", AngleBetweenDeg(HmdQuaternion_FromMatrix(m), q), 0, 1e-6);
	near("vecCross(x, y) is z", vecCross({ 1, 0, 0 }, { 0, 1, 0 }).v[2], 1, 0);

	// Needs pivoting: the first pivot is zero.
	double a[9] = { 0, 2, 1, 1, 1, 1, 2, 1, 3 }, b[3] = { 7, 6, 13 }, sol[3];
	expect(solveLinearSystem(3, a, b, sol), "solves a system that needs pivoting");
	near("its solution", std::fabs(sol[0] - 1) + std::fabs(sol[1] - 2) + std::fabs(sol[2] - 3), 0, 1e-12);
	double s[4] = { 1, 2, 2, 4 }, sb[2] = { 1, 2 }, sx[2];
	expect(!solveLinearSystem(2, s, sb, sx), "refuses a singular system");
}

// --- KalmanFilter.{h,cpp} ---

static void TestKalman()
{
	section("KalmanFilterXYZ: the tracker position filter");

	// The provider's settings (ServerTrackedDeviceProvider.cpp).
	auto make = [](double adaptive) {
		KalmanFilterXYZ f;
		f.SetQ(2.5e-7);
		f.SetR(1.0e-5);
		f.SetAdaptiveGain(adaptive);
		return f;
	};

	KalmanFilterXYZ f = make(4.0);
	vr::HmdVector3d_t first = f.update({ 0.1, 1.2, -0.4 });
	expect(first.v[0] == 0.1 && first.v[1] == 1.2 && first.v[2] == -0.4, "the first measurement passes through");
	vr::HmdVector3d_t second = f.update({ 0.101, 1.2, -0.4 });
	// Primed with P = R; the first gain is (R + Q) / (2R + Q).
	near("first gain (R + Q) / (2R + Q)", (second.v[0] - 0.1) / 0.001, (1.0e-5 + 2.5e-7) / (2.0e-5 + 2.5e-7), 1e-9);

	KalmanFilterXYZ plain = make(0.0), adaptive = make(4.0);
	std::mt19937 rng(7);
	std::normal_distribution<double> jitter(0.0, 0.0005);
	bool same = true;
	for (int i = 0; i < 300; i++)
	{
		vr::HmdVector3d_t z = { jitter(rng), 1.0 + jitter(rng), jitter(rng) };
		vr::HmdVector3d_t a = plain.update(z), b = adaptive.update(z);
		same = same && a.v[0] == b.v[0] && a.v[1] == b.v[1] && a.v[2] == b.v[2];
	}
	expect(same, "jitter below 2 sqrt(R) = 6.3 mm is filtered the same with or without the adaptive gain");

	double plainStep = plain.update({ 0.05, 1.0, 0.0 }).v[0], adaptiveStep = adaptive.update({ 0.05, 1.0, 0.0 }).v[0];
	below("without the adaptive gain a 5 cm jump is followed less than 20 % in one update", plainStep, 0.01);
	near("with it, almost all the way (m)", adaptiveStep, 0.05, 0.0005);

	adaptive.reset();
	vr::HmdVector3d_t again = adaptive.update({ 2, 2, 2 });
	expect(again.v[0] == 2 && again.v[1] == 2 && again.v[2] == 2, "reset re-primes on the next measurement");
}

// --- OneEuroFilter.h ---

static void TestOneEuro()
{
	section("One Euro filter: positions");

	near("alpha at cutoff 1/(2 pi) and dt 1 is one half", oneeuro::alpha(1.0 / (2.0 * oneeuro::PI), 1.0), 0.5, 1e-15);

	oneeuro::Vec3 f;
	f.params = { 1.0, 0.0, 1.0 };
	vr::HmdVector3d_t out = f.filter({ 0, 0, 0 }, 0.01);
	expect(out.v[0] == 0 && f.initialized, "the first sample passes through");
	out = f.filter({ 1, 0, 0 }, 0.01);
	near("a step moves by alpha(minCutoff, dt) when beta is 0", out.v[0], oneeuro::alpha(1.0, 0.01), 1e-15);

	oneeuro::Vec3 slow, fast;
	slow.params = { 1.0, 0.0, 1.0 };
	fast.params = { 1.0, 0.8, 1.0 }; // beta as the provider's device smoothing uses it
	slow.filter({ 0, 0, 0 }, 1.0 / 90.0);
	fast.filter({ 0, 0, 0 }, 1.0 / 90.0);
	for (int i = 1; i <= 45; i++)
	{
		double x = 1.5 * i / 90.0; // moving at 1.5 m/s
		slow.filter({ x, 0, 0 }, 1.0 / 90.0);
		fast.filter({ x, 0, 0 }, 1.0 / 90.0);
	}
	above("beta cuts the lag of a moving target (lag without - with, mm)", (fast.value.v[0] - slow.value.v[0]) * 1000.0, 50.0);

	vr::HmdVector3d_t held = fast.value, deriv = fast.deriv;
	fast.filter({ 9, 9, 9 }, 1.0 / 90.0, 0.0);
	expect(fast.value.v[0] == held.v[0] && fast.deriv.v[0] == deriv.v[0], "confidence 0 ignores the sample");
	fast.snap({ 3, 2, 1 });
	expect(fast.value.v[0] == 3 && fast.deriv.v[0] == 0, "snap jumps there and forgets the speed");

	section("One Euro filter: rotations");

	oneeuro::Quat q;
	q.params = { 1.0, 0.0, 1.0 };
	vr::HmdQuaternion_t start = Euler(20, 10, 0), target = Euler(50, 10, 0);
	vr::HmdQuaternion_t got = q.filter({ start.w * 3, start.x * 3, start.y * 3, start.z * 3 }, 1.0 / 90.0);
	near("the first sample passes through, normalized (deg)", AngleBetweenDeg(got, start), 0, 1e-6);
	near("and has unit length", got.w * got.w + got.x * got.x + got.y * got.y + got.z * got.z, 1, 1e-12);
	got = q.filter({ -start.w, -start.x, -start.y, -start.z }, 1.0 / 90.0);
	near("-q is the same rotation, not a half turn away (deg)", AngleBetweenDeg(got, start), 0, 1e-6);
	for (int i = 0; i < 180; i++)
		got = q.filter(target, 1.0 / 90.0);
	below("two seconds later it has reached a 30 deg step (deg)", AngleBetweenDeg(got, target), 0.1);
	vr::HmdQuaternion_t before = q.value;
	q.filter(start, 1.0 / 90.0, 0.0);
	near("confidence 0 ignores the sample (deg)", AngleBetweenDeg(q.value, before), 0, 1e-9);
}

// --- LatencyPredictor.h ---

struct Motion1D
{
	// Position along one axis, and its derivative: two sines, so speed and acceleration both vary.
	static double X(double t) { return 0.3 * std::sin(2 * POSE_PI * 0.7 * t) + 0.1 * std::sin(2 * POSE_PI * 1.9 * t); }
	static double V(double t) { return 0.3 * 2 * POSE_PI * 0.7 * std::cos(2 * POSE_PI * 0.7 * t) + 0.1 * 2 * POSE_PI * 1.9 * std::cos(2 * POSE_PI * 1.9 * t); }
};

static void TestLatencyPredictor()
{
	section("Latency predictor: the learner");

	latency::Rls3 rls;
	rls.init(0.03);
	near("init starts from the clock offset", rls.th[0], 0.03, 0);
	std::mt19937 rng(3);
	std::uniform_real_distribution<double> u(-2.0, 2.0);
	const double truth[3] = { 0.045, 0.0012, -0.0004 };
	// Its prior is tight (P starts at 1e-3, 1e-5, 1e-5), so without forgetting it learns slowly.
	for (int i = 0; i < 2000; i++)
	{
		double f[3] = { u(rng), 10 * u(rng), 10 * u(rng) };
		rls.update(f, truth[0] * f[0] + truth[1] * f[1] + truth[2] * f[2]);
	}
	near("without forgetting, 2000 updates get partway on velocity", rls.th[0], 0.040954, 1e-5);
	// The channel forgets with a 5 s time constant at every update: 40 s at 250 Hz.
	for (int i = 0; i < 10000; i++)
	{
		rls.forget(std::exp(-0.004 / 5.0), 1.0);
		double f[3] = { u(rng), 10 * u(rng), 10 * u(rng) };
		rls.update(f, truth[0] * f[0] + truth[1] * f[1] + truth[2] * f[2]);
	}
	near("with it, learns the lead on velocity", rls.th[0], truth[0], 1e-5);
	near("and on acceleration", rls.th[1], truth[1], 1e-5);
	near("and on the acceleration change", rls.th[2], truth[2], 1e-5);
	auto trace = [&] { return rls.P[0][0] + rls.P[1][1] + rls.P[2][2]; };
	double before = trace();
	rls.forget(0.5, 1.0);
	near("forgetting with lambda 0.5 doubles P", trace() / before, 2.0, 1e-12);
	rls.forget(1e-4, 1.0);
	near("but trace(P) is capped at pMax", trace(), 1.0, 1e-12);

	latency::NoiseFloor floor{ 0.1, 0.1 };
	for (int i = 0; i <= 25; i++)
		floor.add(0.02, i * 0.004);
	near("the noise floor drops to a quieter level within 0.1 s", floor.est, 0.02, 1e-12);
	for (int i = 26; i <= 2525; i++)
		floor.add(1.0, i * 0.004);
	near("and rises only 0.05 % per 0.1 s: 5 % in 10 s", floor.est / 0.02, 1.05, 0.005);

	// SteamVR extrapolates poses by hs with their velocity. The channel learns what that misses when
	// the pose is also tau seconds old, and adds it.
	const double tau = 0.040, hs = 0.020, dt = 1.0 / 250.0;
	std::normal_distribution<double> noise(0.0, 0.002);

	section("Latency predictor: position channel on a moving device");
	{
		auto dev = std::make_unique<latency::Device>();
		double worstStill = 0.0;
		for (int i = 0; i < 250; i++) // still: only velocity noise, mm/s
		{
			double t = i * dt;
			vr::HmdVector3d_t d = dev->position.step(t, { 0, 1, 0 }, { 1, 0, 0, 0 }, { noise(rng) * 0.5, 0, noise(rng) * 0.5 }, tau, hs);
			worstStill = Worse(vecNorm(d), worstStill);
		}
		below("holding still adds nothing (mm)", worstStill * 1000.0, 0.05);

		dev->reset();
		long countBefore = 0;
		double withoutBefore = 0, withBefore = 0, sumLead = 0;
		int leads = 0;
		for (int i = 0; i < 250 * 40; i++)
		{
			double t = 10.0 + i * dt;
			vr::HmdVector3d_t x = { Motion1D::X(t), 1.0, 0.5 * Motion1D::X(t + 0.3) };
			vr::HmdVector3d_t v = { Motion1D::V(t), 0.0, 0.5 * Motion1D::V(t + 0.3) };
			dev->position.step(t, x, { 1, 0, 0, 0 }, vecAdd(v, { noise(rng), noise(rng), noise(rng) }), tau, hs);
			if (i == 250 * 20)
			{
				countBefore = dev->position.errCount;
				withoutBefore = dev->position.errWithout;
				withBefore = dev->position.errWith;
			}
			if (i > 250 * 20)
			{
				sumLead += dev->position.rls.th[0];
				leads++;
			}
		}
		const auto& c = dev->position;
		long n = c.errCount - countBefore;
		double rmsWithout = std::sqrt((c.errWithout - withoutBefore) / n) * 1000.0, rmsWith = std::sqrt((c.errWith - withBefore) / n) * 1000.0;
		std::printf("     position error over the last 20 s: %.2f mm without, %.2f mm with, lead %.1f ms\n", rmsWithout, rmsWith, sumLead / leads * 1000.0);
		below("compensation cuts the position error to under a third", rmsWith / rmsWithout, 0.33);
		near("the learned lead on velocity is about tau (ms)", sumLead / leads * 1000.0, tau * 1000.0, 5.0);
		above("the motion gate is open", c.lastGate, 0.9);

		dev->position.step(c.lastT + 0.5, { 0, 1, 0 }, { 1, 0, 0, 0 }, { 0, 0, 0 }, tau, hs);
		expect(dev->position.seqNext == 1, "a gap of more than 0.1 s starts the history again");
	}

	section("Latency predictor: rotation channel on a turning device");
	{
		auto dev = std::make_unique<latency::Device>();
		long countBefore = 0;
		double withoutBefore = 0, withBefore = 0;
		for (int i = 0; i < 250 * 40; i++)
		{
			double t = i * dt;
			// Yaw and pitch angles follow Motion1D in radians; angular velocity in the world frame.
			double yaw = 2.0 * Motion1D::X(t), pitch = Motion1D::X(t + 0.5);
			double yawRate = 2.0 * Motion1D::V(t), pitchRate = Motion1D::V(t + 0.5);
			vr::HmdQuaternion_t qYaw = AxisAngle(0, 1, 0, yaw), q = qYaw * AxisAngle(1, 0, 0, pitch);
			double pitchAxis[3] = { 1, 0, 0 };
			vr::HmdVector3d_t w = vecAdd({ 0, yawRate, 0 }, vecScale(quaternionRotateVector(qYaw, pitchAxis), pitchRate));
			dev->rotation.step(t, { 0, 1, 0 }, q, vecAdd(w, { noise(rng), noise(rng), noise(rng) }), tau, hs);
			if (i == 250 * 20)
			{
				countBefore = dev->rotation.errCount;
				withoutBefore = dev->rotation.errWithout;
				withBefore = dev->rotation.errWith;
			}
		}
		const auto& c = dev->rotation;
		long n = c.errCount - countBefore;
		double rmsWithout = Deg(std::sqrt((c.errWithout - withoutBefore) / n)), rmsWith = Deg(std::sqrt((c.errWith - withBefore) / n));
		std::printf("     rotation error over the last 20 s: %.3f deg without, %.3f deg with\n", rmsWithout, rmsWith);
		below("compensation cuts the rotation error to under a quarter", rmsWith / rmsWithout, 0.25);
	}
}

// --- AlignmentEstimator.h: YawTranslationEstimator ---

// The SLAM headset's world drifts against the lighthouse world. The estimator follows the yaw and
// translation that map raw (SLAM) head positions onto corrected (lighthouse) ones.
struct DriftRun
{
	align::YawTranslationEstimator est;
	std::mt19937 rng{ 11 };
	double t = 0.0, dt = 1.0 / 90.0;
	double yaw = 0.4, scale = 1.0;
	vr::HmdVector3d_t translation = { 0.3, -0.05, 1.2 };
	double confidence = 0.9, quality = 1.0;
	int snaps = 0;
	double lastSnapAt = -1.0;

	void Step()
	{
		std::normal_distribution<double> yawNoise(0.0, Rad(0.02)), posNoise(0.0, 0.0003);
		vr::HmdQuaternion_t rawRotation = Euler(20 * std::sin(0.25 * t), 5 * std::sin(0.4 * t), 0);
		vr::HmdVector3d_t raw = { 0.1 * std::sin(0.3 * t), 1.6 + 0.01 * std::sin(0.5 * t), 0.05 * std::cos(0.2 * t) };
		vr::HmdVector3d_t corrected = vecAdd(quaternionRotateVector(quaternionFromYaw(yaw), vecScale(raw, scale)), translation);
		corrected = vecAdd(corrected, { posNoise(rng), posNoise(rng), posNoise(rng) });
		if (est.update(wrapRad(yaw + yawNoise(rng)), corrected, raw, rawRotation, scale, confidence, dt, quality))
		{
			snaps++;
			lastSnapAt = t;
		}
		t += dt;
	}
	void Run(double seconds)
	{
		for (int n = (int)std::lround(seconds / dt); n > 0; n--)
			Step();
	}
	void Jump(double dYawDeg, const vr::HmdVector3d_t& dT)
	{
		yaw = wrapRad(yaw + Rad(dYawDeg));
		translation = vecAdd(translation, dT);
	}
	double YawErrorDeg() const { return Deg(std::fabs(wrapRad(est.yaw - yaw))); }
	double TranslationErrorMm() const { return DistanceMm(est.translation, translation); }
};

static void TestDriftEstimator()
{
	section("Drift estimator: holding a steady alignment");
	{
		DriftRun run;
		run.Step();
		expect(run.est.valid, "the first sample sets the alignment");
		run.Run(20);
		expect(run.snaps == 0 && run.est.jumps == 0, "no jumps without a drift jump");
		below("yaw error (deg)", run.YawErrorDeg(), 0.01);
		below("translation error (mm)", run.TranslationErrorMm(), 1.0);
		near("sigma yaw settles at its floor (deg)", Deg(run.est.sigmaYaw()), 0.02, 0.005);
	}

	section("Drift estimator: slow drift is followed without jumps");
	{
		DriftRun run;
		run.Run(5);
		double worst = 0.0;
		for (int i = 0; i < 30 * 90; i++)
		{
			run.yaw = wrapRad(run.yaw + Rad(0.02) * run.dt); // 1.2 deg a minute
			run.translation.v[0] += 0.0005 * run.dt;
			run.Step();
			if (i > 10 * 90)
				worst = Worse(run.YawErrorDeg(), worst);
		}
		expect(run.est.jumps == 0, "no jumps");
		below("worst yaw lag (deg)", worst, 0.15);
	}

	section("Drift estimator: a small drift jump snaps");
	{
		DriftRun run;
		run.Run(10);
		run.Jump(1.0, { 0.02, 0, -0.01 });
		double jumpAt = run.t;
		run.Run(3);
		expect(run.est.jumps == 1 && run.snaps == 1, "one jump");
		below("snapped within (s)", run.lastSnapAt - jumpAt, 0.5);
		below("yaw error after (deg)", run.YawErrorDeg(), 0.05);
		below("translation error after (mm)", run.TranslationErrorMm(), 3.0);
		near("lastJumpYaw reports the step (deg)", Deg(run.est.lastJumpYaw), 1.0, 0.1);
	}

	section("Drift estimator: a big drift jump is collected, then snapped");
	{
		DriftRun run;
		run.Run(10);
		run.Jump(8.0, { 0.15, 0, 0.1 });
		double jumpAt = run.t;
		run.Run(3);
		expect(run.est.resnaps == 1 && run.est.jumps == 1, "one resnap");
		below("snapped within (s)", run.lastSnapAt - jumpAt, 0.2);
		below("yaw error after (deg)", run.YawErrorDeg(), 0.05);
		below("translation error after (mm)", run.TranslationErrorMm(), 3.0);
	}

	section("Drift estimator: a big jump without tracking quality is not taken");
	{
		DriftRun run;
		run.Run(10);
		double yawBefore = run.est.yaw;
		run.quality = 0.2;
		run.Jump(8.0, { 0.15, 0, 0.1 });
		run.Run(3);
		expect(run.est.jumps == 0, "no jump");
		near("yaw stays (deg)", Deg(run.est.yaw), Deg(yawBefore), 1e-9);
	}

	section("Drift estimator: without confidence nothing moves");
	{
		DriftRun run;
		run.Run(10);
		double yawBefore = run.est.yaw;
		vr::HmdVector3d_t translationBefore = run.est.translation;
		run.confidence = 0.0;
		run.quality = 0.0;
		run.Jump(1.0, { 0.02, 0, 0 });
		run.Run(5);
		expect(run.est.jumps == 0, "no jump");
		expect(run.est.yaw == yawBefore, "yaw unchanged");
		below("translation unchanged (mm)", DistanceMm(run.est.translation, translationBefore), 1e-9);
	}

	section("Drift estimator: a flip-flop is reverted, then refused");
	{
		DriftRun run;
		run.Run(10);
		double yawA = run.yaw;
		run.Jump(1.5, { 0.03, 0, 0 });
		run.Run(3);
		expect(run.est.jumps == 1 && !run.est.lastSnapReverted, "first jump taken");
		run.Jump(-1.5, { -0.03, 0, 0 });
		run.Run(3);
		expect(run.est.reverts == 1 && run.est.lastSnapReverted, "jumping back within 12 s reverts");
		expect(run.est.unstable(), "and latches the measurement unstable");
		near("yaw is back (deg)", Deg(wrapRad(run.est.yaw - yawA)), 0, 0.05);
		uint32_t refusals = run.est.refusals;
		run.Jump(1.5, { 0.03, 0, 0 });
		for (int i = 0; i < 3 * 90 && run.est.refusals == refusals; i++)
			run.Step();
		above("jumping to the rejected alignment again is refused (refusals)", run.est.refusals, refusals);
		below("at the refusal yaw is still at the kept alignment (deg)", Deg(std::fabs(wrapRad(run.est.yaw - yawA))), 0.1);
		// Only the snap is refused. At constant confidence the slow update still follows, with its
		// time constant of about 3.7 s. (The provider lowers confidence while unstable.)
		run.Run(3);
		near("3 s later it has followed only at the slow rate (deg)", Deg(std::fabs(wrapRad(run.est.yaw - yawA))), 0.83, 0.15);
		expect(run.est.jumps == 2, "without another jump");
	}

	section("Drift estimator: rebase keeps corrected positions where they were");
	{
		DriftRun run;
		run.scale = 1.05;
		run.Run(5);
		auto map = [&](const vr::HmdVector3d_t& raw) {
			return vecAdd(quaternionRotateVector(run.est.rotation(), vecScale(raw, run.scale)), run.est.translation);
		};
		const vr::HmdVector3d_t points[3] = { { 0, 1.6, 0 }, { 1.5, 0.2, -2 }, { -3, 1, 0.5 } };
		vr::HmdVector3d_t before[3];
		for (int i = 0; i < 3; i++) before[i] = map(points[i]);
		// The raw world jumps by J: raw' = RotY(dYaw) raw + dT.
		const double dYaw = Rad(12);
		const vr::HmdVector3d_t dT = { 0.4, 0.0, -0.25 };
		uint32_t jumps = run.est.jumps;
		run.est.rebase(dYaw, dT, run.scale);
		double worst = 0.0;
		for (int i = 0; i < 3; i++)
			worst = Worse(DistanceMm(map(vecAdd(quaternionRotateVector(quaternionFromYaw(dYaw), points[i]), dT)), before[i]), worst);
		below("worst corrected position change (mm)", worst, 1e-9);
		expect(run.est.jumps == jumps + 1, "counts as a jump");

		vr::HmdVector3d_t t0 = run.est.translation;
		vr::HmdQuaternion_t tilt = AxisAngle(1, 0, 0, Rad(0.5));
		run.est.absorbTiltStep(tilt);
		below("absorbTiltStep turns the translation back by the tilt step (mm)", DistanceMm(run.est.translation, quaternionRotateVector(quaternionConjugate(tilt), t0)), 1e-9);
	}
}

// --- AlignmentEstimator.h: ClockAligner ---

// Looking around while swaying. Unless smooth, the head also bobs a few centimetres at walking pace.
static void HeadMotion(double t, vr::HmdQuaternion_t& rot, vr::HmdVector3d_t& pos, bool smooth = false)
{
	rot = Euler(Deg(0.8 * std::sin(2.0 * t) + 0.3 * std::sin(5.1 * t)), Deg(0.3 * std::sin(1.7 * t)), 0);
	pos = { 0.25 * std::sin(1.9 * t) + 0.1 * std::sin(4.3 * t), 1.6 + 0.03 * std::sin(2.9 * t), 0.2 * std::cos(1.3 * t) };
	if (!smooth)
		pos = vecAdd(pos, { 0.04 * std::sin(9.7 * t), 0.02 * std::sin(11.0 * t), 0.03 * std::sin(12.3 * t) });
}

// The tracker shows the head's motion lateSeconds after the headset does, in a frame of its own.
static std::unique_ptr<align::ClockAligner> RunClock(double lateSeconds, double seconds, bool still = false, bool glitch = false, bool smooth = false)
{
	auto clock = std::make_unique<align::ClockAligner>();
	const vr::HmdQuaternion_t frameRot = Euler(-70, 3, 1);
	const vr::HmdVector3d_t frameShift = { 1.0, 2.0, -0.5 };
	int h = 0, k = 0;
	const double hmdDt = 1.0 / 90.0, trackerDt = 1.0 / 120.0;
	while (true)
	{
		double th = h * hmdDt, tk = 0.0021 + k * trackerDt;
		double now = (std::min)(th, tk);
		if (now > seconds) break;
		vr::HmdQuaternion_t rot;
		vr::HmdVector3d_t pos;
		if (th <= tk)
		{
			HeadMotion(still ? 0.0 : th, rot, pos, smooth);
			if (glitch && h == 270) pos.v[0] += 1.0;
			clock->addHmdPose(th, rot, pos);
			h++;
		}
		else
		{
			HeadMotion(still ? 0.0 : tk - lateSeconds, rot, pos, smooth);
			clock->addTrackerPose(tk, quaternionNormalize(frameRot * rot), vecAdd(quaternionRotateVector(frameRot, pos), frameShift));
			k++;
		}
		if (clock->due(now))
			clock->solve(now);
	}
	return clock;
}

static void TestClockAligner()
{
	section("Clock alignment: finds how late the tracker is");
	for (double late : { 0.0, 0.035, 0.120 })
	{
		auto clock = RunClock(late, 10.0);
		char what[96];
		std::snprintf(what, sizeof what, "rotation tau, tracker %.0f ms late (ms)", late * 1000);
		expect(clock->rot.primed && clock->pos.primed, "both channels primed");
		near(what, clock->tauRot() * 1000, late * 1000, 2.0);
		std::snprintf(what, sizeof what, "position tau, tracker %.0f ms late (ms)", late * 1000);
		near(what, clock->tauPos() * 1000, late * 1000, 2.0);
	}

	section("Clock alignment: needs motion, and ignores a glitch");
	{
		auto still = RunClock(0.035, 10.0, true);
		expect(!still->rot.primed && !still->pos.primed, "holding still finds nothing");
		// Position speed has to change within 50 ms (prominenceDistance) for its correlation peak to
		// stand out; slow sway alone doesn't. Rotation here still has a fast enough component.
		auto smooth = RunClock(0.035, 10.0, false, false, true);
		expect(smooth->rot.primed && !smooth->pos.primed, "smooth sway alone primes rotation but not position");
		auto glitch = RunClock(0.035, 10.0, false, true);
		near("a 1 m headset glitch at 3 s doesn't move position tau (ms)", glitch->tauPos() * 1000, 35, 2.0);
	}

	section("Clock alignment: votes");
	{
		align::ClockAligner::Channel c;
		c.vote(0.04, -0.05, 0.25, 0.25);
		near("the first vote is taken as is", c.tau, 0.04, 0);
		c.vote(0.20, -0.05, 0.25, 0.25);
		near("then moves a quarter of the way to the median (two votes: their mean)", c.tau, 0.06, 1e-12);
		c.vote(0.04, -0.05, 0.25, 0.25);
		near("with three, the outlier no longer counts", c.tau, 0.055, 1e-12);
		align::ClockAligner::Channel d;
		d.vote(0.5, -0.05, 0.25, 0.25);
		near("votes are clamped to tauMax", d.tau, 0.25, 0);
		d.vote(0.1, -0.05, 0.25, 0.25);
		// Median of (0.5, 0.1) is 0.3, clamped to 0.25: no change.
		near("then follow the median a quarter of the way", d.tau, 0.25, 1e-12);
	}
}

// --- AlignmentEstimator.h: MountRefiner ---

struct MountTruth
{
	vr::HmdVector3d_t rotation = { 0, 0, 0 };    // the stored mount's rotation error, rotation vector
	vr::HmdVector3d_t translation = { 0, 0, 0 }; // its offset error, metres in the head frame
	double scale = 0.0;                          // the headset scale's error
	vr::HmdVector3d_t worldTilt = { 0, 0, 0 };   // the lighthouse world's tilt from level, rotation vector
	double noiseMm = 0.0, noiseDeg = 0.0;
};

struct MountResult
{
	align::MountRefiner refine;
	int evaluations = 0;
	vr::HmdQuaternion_t worldTilt = { 1, 0, 0, 0 }; // the tilt the refiner's steps add up to
	int tiltSteps = 0;
};

// Ten minutes of walking a circle while looking around, at 30 Hz.
static std::unique_ptr<MountResult> RunMount(const MountTruth& truth, double seconds = 600.0)
{
	auto result = std::make_unique<MountResult>();
	std::mt19937 rng(5);
	std::normal_distribution<double> unit(0.0, 1.0);
	const double yaw = 0.3, dt = 1.0 / 30.0;
	const vr::HmdVector3d_t world = { 0.4, -0.1, 1.3 };
	for (int i = 0; i * dt < seconds; i++)
	{
		double t = i * dt;
		vr::HmdQuaternion_t raw = Euler(360.0 * t / 40.0, 30 * std::sin(0.7 * t), 20 * std::sin(0.45 * t + 1));
		vr::HmdVector3d_t rawPos = { std::cos(2 * POSE_PI * t / 23), 1.6 + 0.1 * std::sin(0.9 * t), std::sin(2 * POSE_PI * t / 23) };
		vr::HmdQuaternion_t headRotation = quaternionNormalize(quaternionFromYaw(yaw) * raw * quaternionFromRotationVector(truth.rotation));
		vr::HmdVector3d_t headPosition = vecAdd(quaternionRotateVector(quaternionFromYaw(yaw), vecScale(rawPos, 1.0 + truth.scale)), world);
		headPosition = vecAdd(headPosition, quaternionRotateVector(headRotation, truth.translation));
		const vr::HmdQuaternion_t tilt = quaternionFromRotationVector(truth.worldTilt);
		headRotation = quaternionNormalize(tilt * headRotation);
		headPosition = quaternionRotateVector(tilt, headPosition);
		if (truth.noiseMm > 0)
		{
			headPosition = vecAdd(headPosition, vecScale({ unit(rng), unit(rng), unit(rng) }, truth.noiseMm / 1000.0));
			headRotation = quaternionNormalize(quaternionFromRotationVector(vecScale({ unit(rng), unit(rng), unit(rng) }, Rad(truth.noiseDeg))) * headRotation);
		}
		// As the provider does: take out the world tilt found so far, and restart after each tilt step.
		const vr::HmdQuaternion_t invTilt = quaternionConjugate(result->worldTilt);
		result->refine.add(quaternionNormalize(invTilt * headRotation), quaternionRotateVector(invTilt, headPosition), raw, rawPos, yaw, 1.0, dt);
		align::MountRefiner::Delta applied;
		if (result->refine.evaluate(applied))
		{
			result->evaluations++;
			if (vecNorm(applied.tilt) > 0.0)
			{
				result->worldTilt = quaternionNormalize(result->worldTilt * quaternionFromRotationVector(applied.tilt));
				result->tiltSteps++;
				result->refine.clearSums();
			}
		}
	}
	return result;
}

static void TestMountRefiner()
{
	section("Mount refinement: a correct mount is left alone");
	{
		MountTruth truth;
		truth.noiseMm = 1.0;
		truth.noiseDeg = 0.1;
		auto r = RunMount(truth);
		above("blocks evaluated", r->evaluations, 5);
		expect(r->refine.applied == 0, "nothing applied");
		expect(!r->refine.suspected, "not suspected");
	}

	section("Mount refinement: a mount that is off is walked back");
	{
		MountTruth truth;
		truth.rotation = { Rad(1.2), 0.0, Rad(-0.9) };
		truth.translation = { 0.008, 0.0, -0.012 };
		truth.scale = 0.004;
		auto r = RunMount(truth);
		const auto& m = r->refine;
		std::printf("     after %d blocks: rotation (%.3f, %.3f, %.3f) deg, translation (%.2f, %.2f, %.2f) mm, scale %.4f, %u applied\n",
			r->evaluations, Deg(m.rotation.v[0]), Deg(m.rotation.v[1]), Deg(m.rotation.v[2]),
			m.translation.v[0] * 1000, m.translation.v[1] * 1000, m.translation.v[2] * 1000, m.scale, m.applied);
		above("refinements applied", m.applied, 1);
		// The solves are ridge-regularized towards zero (ridge 0.05, spreadRidge 0.25 for scale), so
		// they stop about 95 % of the way, and scale about 80 %.
		near("rotation x, 95 % of 1.2 (deg)", Deg(m.rotation.v[0]), 1.14, 0.05);
		near("rotation y (deg)", Deg(m.rotation.v[1]), 0.0, 0.05);
		near("rotation z, 95 % of -0.9 (deg)", Deg(m.rotation.v[2]), -0.855, 0.05);
		near("translation x, 95 % of 8 (mm)", m.translation.v[0] * 1000, 7.6, 0.5);
		near("translation y (mm)", m.translation.v[1] * 1000, 0, 1.0);
		near("translation z, 95 % of -12 (mm)", m.translation.v[2] * 1000, -11.4, 0.5);
		near("scale, 80 % of 0.004", m.scale, 0.0032, 0.0003);
		vr::HmdQuaternion_t base = Euler(10, 80, -5);
		near("effectiveRotation undoes the rotation (deg)",
			AngleBetweenDeg(m.effectiveRotation(base), quaternionNormalize(base * quaternionFromRotationVector(vecScale(m.rotation, -1.0)))), 0, 1e-9);
	}

	section("Mount refinement: steps and total are limited");
	{
		MountTruth truth;
		truth.rotation = { Rad(3.3), 0.0, 0.0 };
		auto r = RunMount(truth);
		std::printf("     3.3 deg off: %.4f deg after %u steps\n", Deg(r->refine.rotationAngle()), r->refine.applied);
		near("a mount 3.3 deg off stops at maxRotation (deg)", Deg(r->refine.rotationAngle()), 3.0, 0.001);
		expect(r->refine.applied == 6, "in six steps of stepRotation, 0.5 deg");
		expect(r->refine.suspected, "and is suspected (over 3 deg)");
	}
	{
		// The candidate is clamped to maxRotation before the holdout check, so with the mount further
		// off than that, a step stops paying off (after <= 0.7 x before) well short of the cap.
		MountTruth truth;
		truth.rotation = { Rad(6.0), 0.0, 0.0 };
		auto r = RunMount(truth);
		std::printf("     6 deg off: %.4f deg after %u steps\n", Deg(r->refine.rotationAngle()), r->refine.applied);
		near("a mount 6 deg off stalls at 2 deg", Deg(r->refine.rotationAngle()), 2.0, 0.001);
		expect(r->refine.applied == 4, "after four steps");
		expect(r->refine.suspected, "and is suspected");
	}

	section("Mount refinement: a tilted lighthouse world is levelled");
	{
		MountTruth truth;
		truth.worldTilt = { Rad(0.8), 0.0, Rad(-0.6) };
		auto r = RunMount(truth, 1200.0);
		vr::HmdVector3d_t found = quaternionToRotationVector(r->worldTilt);
		std::printf("     found tilt (%.3f, %.3f, %.3f) deg in %d steps, %d blocks\n",
			Deg(found.v[0]), Deg(found.v[1]), Deg(found.v[2]), r->tiltSteps, r->evaluations);
		// Steps of tiltStep (0.3 deg) until the rest is below minImprovementTilt (0.1 deg).
		expect(r->tiltSteps == 3, "three steps of 0.3 deg for a 1 deg tilt");
		near("leaving 0.1 deg (deg)", AngleBetweenDeg(r->worldTilt, quaternionFromRotationVector(truth.worldTilt)), 0.1, 0.01);
		below("mount rotation left alone (deg)", Deg(r->refine.rotationAngle()), 0.05);
	}

	section("Mount refinement handoff: the drift estimator follows a refined mount");
	{
		// The provider's head pose: the tracker's pose, then the stored mount with the refiner's correction.
		align::MountRefiner refine;
		refine.rotation = { Rad(0.4), Rad(-0.2), Rad(0.3) };
		refine.translation = { 0.004, -0.002, 0.006 };
		refine.scale = 0.002;
		const vr::HmdQuaternion_t trackerRot = Euler(-50, 20, 10), offsetRot = Euler(170, -80, 5);
		const vr::HmdVector3d_t trackerPos = { 0.7, 1.5, -1.1 }, offsetT = { 0.02, -0.09, 0.1 };
		const vr::HmdQuaternion_t headRotationBase = quaternionNormalize(trackerRot * offsetRot);
		auto head = [&](vr::HmdQuaternion_t& rot, vr::HmdVector3d_t& pos) {
			rot = quaternionNormalize(trackerRot * refine.effectiveRotation(offsetRot));
			pos = vecAdd(trackerPos, quaternionRotateVector(trackerRot, refine.effectiveTranslation(offsetRot, offsetT)));
		};
		vr::HmdQuaternion_t rot0;
		vr::HmdVector3d_t pos0;
		head(rot0, pos0);
		vr::HmdVector3d_t base = vecAdd(trackerPos, quaternionRotateVector(trackerRot, offsetT));
		below("effectiveTranslation moves the head by -headRotationBase * translation (mm)",
			DistanceMm(pos0, vecSub(base, quaternionRotateVector(headRotationBase, refine.translation))), 1e-9);

		// The same head in SLAM space, and an estimator that maps one onto the other.
		const double yaw = 0.7;
		const vr::HmdQuaternion_t rawRot = quaternionNormalize(quaternionConjugate(quaternionFromYaw(yaw)) * rot0);
		const vr::HmdVector3d_t rawPos = { 1.2, 1.6, -0.8 };
		const double scaleBefore = refine.effectiveScale(1.0);
		align::YawTranslationEstimator est;
		est.valid = true;
		est.yaw = yaw;
		est.translation = vecSub(pos0, quaternionRotateVector(est.rotation(), vecScale(rawPos, scaleBefore)));

		// One refinement step, as evaluate() hands it over.
		align::MountRefiner::Delta d;
		d.rotation = { Rad(0.3), Rad(0.2), Rad(-0.25) };
		d.translation = { 0.006, 0.003, -0.008 };
		d.scale = 0.003;
		refine.rotation = vecAdd(refine.rotation, d.rotation);
		refine.translation = vecAdd(refine.translation, d.translation);
		refine.scale += d.scale;
		vr::HmdQuaternion_t rot1;
		vr::HmdVector3d_t pos1;
		head(rot1, pos1);
		auto mapped = [&] { return vecAdd(quaternionRotateVector(est.rotation(), vecScale(rawPos, refine.effectiveScale(1.0))), est.translation); };
		above("without absorbing it the estimator would be off by (mm)", DistanceMm(mapped(), pos1), 5.0);

		est.absorbRefinement(d.rotation, d.translation, d.scale, rawRot, rawPos, headRotationBase, 1.0, scaleBefore);
		near("with it, yaw matches the refined head (deg)",
			Deg(wrapRad(est.yaw - quaternionYawRad(quaternionProjectYaw(quaternionNormalize(rot1 * quaternionConjugate(rawRot)))))), 0.0, 0.01);
		below("and so does position (mm)", DistanceMm(mapped(), pos1), 0.1);
	}
}

// --- StayAligned.h: frames, step detector and EKF ---

static void TestStayParts()
{
	section("Stay Aligned: frame algebra");
	{
		stay::Frame a = { Rad(30), { 0.2, 0.1, -0.4 } }, b = { Rad(-75), { -1.0, 0.0, 0.3 } };
		vr::HmdVector3d_t p = { 0.5, 1.6, 2.0 };
		below("Apply(a * b) = Apply(a) after Apply(b) (mm)", DistanceMm(stay::Apply(stay::Mul(a, b), p), stay::Apply(a, stay::Apply(b, p))), 1e-9);
		stay::Frame id = stay::Mul(a, stay::Inv(a));
		below("a * inverse(a) is identity", std::fabs(id.yaw) + vecNorm(id.t), 1e-12);
		double v[3] = { 0.5, 1.6, 2.0 };
		below("RotY turns like quaternionFromYaw (mm)", DistanceMm(stay::RotY(Rad(40), p), quaternionRotateVector(quaternionFromYaw(Rad(40)), v)), 1e-9);
	}

	// A still head at 90 Hz with tracking noise; from stepAt on, every pose is moved by J.
	auto detect = [](const stay::Frame& J, bool spikeOnly, int& detections, stay::StepFit& fit) {
		stay::StepDetector det;
		det.reset();
		std::mt19937 rng(9);
		std::normal_distribution<double> yawNoise(0.0, Rad(0.01)), posNoise(0.0, 0.0002);
		detections = 0;
		for (int i = 0; i < 360; i++)
		{
			double t = i / 90.0;
			stay::Sample s = { t, 0.5 + 0.02 * std::sin(t), { 0.2 + 0.01 * std::sin(0.7 * t), 1.6, -0.3 } };
			bool moved = spikeOnly ? i == 180 : i >= 180;
			if (moved)
			{
				s.yaw = wrapRad(s.yaw + J.yaw);
				s.p = stay::Apply(J, s.p);
			}
			s.yaw += yawNoise(rng);
			s.p = vecAdd(s.p, { posNoise(rng), posNoise(rng), posNoise(rng) });
			stay::StepFit f;
			if (det.push(s, f))
			{
				detections++;
				fit = f;
			}
		}
	};

	section("Stay Aligned: step detector");
	{
		const stay::Frame J = { Rad(5), { 0.10, 0.0, 0.05 } };
		int n;
		stay::StepFit f;
		detect(J, false, n, f);
		expect(n == 1, "a recenter is one step");
		near("its yaw (deg)", Deg(f.yaw), 5, 0.05);
		below("its translation (mm)", DistanceMm(f.d, J.t), 2.0);
		above("its test statistic", f.T, 40.0);
		detect(J, true, n, f);
		expect(n == 0, "a one-pose spike is not a step");
		detect({ Rad(0.1), { 0.002, 0, 0 } }, false, n, f);
		expect(n == 0, "a step under 0.3 deg and 5 mm is ignored");
	}

	section("Stay Aligned: EKF");
	{
		stay::Ekf3 ekf;
		ekf.reset(0.005, Rad(0.3));
		near("reset sets the position sigma", std::sqrt(ekf.P[0][0]), 0.005, 1e-15);
		const double H[2][3] = { { 1, 0, 0 }, { 0, 1, 0 } };
		const double far[2] = { 0.5, 0.0 };
		expect(!ekf.update(far, H, 0.03 * 0.03, 1.0, 1.0) && ekf.rejected == 1, "an innovation past chi2 13.8 is rejected");
		expect(ekf.C.t.v[0] == 0.0, "and changes nothing");
		const double close[2] = { 0.01, -0.005 };
		expect(ekf.update(close, H, 0.03 * 0.03, 1.0, 1.0) && ekf.accepted == 1, "a small one is accepted");
		expect(ekf.C.t.v[0] > 0.0 && ekf.C.t.v[2] < 0.0, "and pulls the correction its way");
		const double big[2] = { 0.05, 0.0 };
		stay::Ekf3 loose;
		loose.reset(1.0, Rad(10));
		loose.update(big, H, 0.03 * 0.03, 0.001, 1.0);
		near("each update moves at most stepMaxPos (m)", loose.C.t.v[0], 0.001, 1e-12);

		stay::Frame C = { Rad(2), { 0.03, 0.0, -0.02 } }, J = { Rad(40), { 1.0, 0.1, 0.5 } };
		ekf.C = C;
		ekf.follow(J);
		stay::Frame want = stay::Mul(J, stay::Mul(C, stay::Inv(J)));
		near("follow conjugates the correction by the recenter: yaw (deg)", Deg(ekf.C.yaw), Deg(want.yaw), 1e-9);
		below("and translation, flattened (mm)", DistanceMm(ekf.C.t, { want.t.v[0], 0.0, want.t.v[2] }), 1e-9);
		ekf.decay(0.5, 0.0, 0.0);
		near("decay shrinks the correction", Deg(ekf.C.yaw), Deg(want.yaw) * 0.5, 1e-9);
	}
}

int main()
{
	TestPoseMath();
	TestKalman();
	TestOneEuro();
	TestLatencyPredictor();
	TestDriftEstimator();
	TestClockAligner();
	TestMountRefiner();
	TestStayParts();
	std::printf("\n%s: %d failure(s)\n", failures ? "FAILED" : "passed", failures);
	return failures ? 1 : 0;
}
