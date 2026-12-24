// SPDX-License-Identifier: AGPL-3.0-only
// Characterization tests for the driver's pose path: what DriverHost delivers to SteamVR for
// the poses and commands it is given. They go only through its public interface (commands, DeliverDevicePose,
// GetStatus), so they should keep holding when the host is restructured (docs/architecture.md).
//
// The provider's real source and fakes for its surroundings come from FakeDriverHost.h. The pipe is a stub here.

#include "tests/FakeDriverHost.h"

#include <Dense>

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <memory>
#include <string>
#include <vector>

IPCServer::~IPCServer() { }
void IPCServer::Run() { }
void IPCServer::Stop() { }

// --- Checks ---

static int failures = 0;
static void section(const char* name) { std::printf("\n== %s\n", name); }
static void expect(bool ok, const char* what)
{
	std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
	if (!ok) ++failures;
}
static void below(const char* what, double got, double limit)
{
	const bool ok = got < limit; // also false for NaN
	std::printf("%s %-62s %.6g < %.6g\n", ok ? "ok  " : "FAIL", what, got, limit);
	if (!ok) ++failures;
}

// --- Poses. Expectations are worked out with Eigen rather than the driver's own PoseMath.h. ---

using Eigen::Quaterniond;
using Eigen::Vector3d;

struct Rigid
{
	Quaterniond r = Quaterniond::Identity();
	Vector3d t = Vector3d::Zero();

	Rigid operator*(const Rigid& o) const { return { (r * o.r).normalized(), Vector3d(r * o.t + t) }; }
	Rigid inverse() const { const Quaterniond i = r.conjugate(); return { i, Vector3d(-(i * t)) }; }
};
static Quaterniond Turn(double yawDeg, double pitchDeg = 0, double rollDeg = 0)
{
	const double k = EIGEN_PI / 180.0;
	return Quaterniond(Eigen::AngleAxisd(yawDeg * k, Vector3d::UnitY()) * Eigen::AngleAxisd(pitchDeg * k, Vector3d::UnitX()) * Eigen::AngleAxisd(rollDeg * k, Vector3d::UnitZ()));
}
static double DistanceMm(const Rigid& a, const Rigid& b) { return (a.t - b.t).norm() * 1000.0; }
// The larger error. std::max would drop a NaN here, hiding a broken pose.
static double Worse(double a, double b) { return a >= b || std::isnan(a) ? a : b; }
static double AngleDeg(const Rigid& a, const Rigid& b) { return a.r.angularDistance(b.r) * 180.0 / EIGEN_PI; }

static vr::HmdQuaternion_t ToVr(const Quaterniond& q) { return { q.w(), q.x(), q.y(), q.z() }; }
static vr::HmdVector3d_t ToVr(const Vector3d& v) { return { v.x(), v.y(), v.z() }; }
static Quaterniond FromVr(const vr::HmdQuaternion_t& q) { return Quaterniond(q.w, q.x, q.y, q.z); }
static Vector3d FromVr(const double (&v)[3]) { return Vector3d(v[0], v[1], v[2]); }

// A tracked device at `world`, reported the way drivers do: part of it as a driver-to-world transform.
static vr::DriverPose_t MakePose(const Rigid& world, const Rigid& driverToWorld = {})
{
	const Rigid local = driverToWorld.inverse() * world;
	vr::DriverPose_t p = {};
	p.qWorldFromDriverRotation = ToVr(driverToWorld.r);
	p.qDriverFromHeadRotation = { 1, 0, 0, 0 };
	p.qRotation = ToVr(local.r);
	for (int i = 0; i < 3; ++i)
	{
		p.vecWorldFromDriverTranslation[i] = driverToWorld.t[i];
		p.vecPosition[i] = local.t[i];
	}
	p.result = vr::TrackingResult_Running_OK;
	p.poseIsValid = p.deviceIsConnected = true;
	return p;
}
// Where SteamVR puts the device.
static Rigid WorldOf(const vr::DriverPose_t& p)
{
	const Quaterniond world = FromVr(p.qWorldFromDriverRotation), device = FromVr(p.qRotation);
	const Vector3d local = FromVr(p.vecPosition) + device * FromVr(p.vecDriverFromHeadTranslation);
	return { (world * device * FromVr(p.qDriverFromHeadRotation)).normalized(), Vector3d(world * local + FromVr(p.vecWorldFromDriverTranslation)) };
}
static bool Identical(const vr::DriverPose_t& a, const vr::DriverPose_t& b)
{
	auto q = [](const vr::HmdQuaternion_t& x, const vr::HmdQuaternion_t& y) { return x.w == y.w && x.x == y.x && x.y == y.y && x.z == y.z; };
	auto v = [](const double (&x)[3], const double (&y)[3]) { return x[0] == y[0] && x[1] == y[1] && x[2] == y[2]; };
	return a.poseTimeOffset == b.poseTimeOffset && q(a.qWorldFromDriverRotation, b.qWorldFromDriverRotation) &&
		v(a.vecWorldFromDriverTranslation, b.vecWorldFromDriverTranslation) && q(a.qDriverFromHeadRotation, b.qDriverFromHeadRotation) &&
		v(a.vecDriverFromHeadTranslation, b.vecDriverFromHeadTranslation) && v(a.vecPosition, b.vecPosition) && v(a.vecVelocity, b.vecVelocity) &&
		v(a.vecAcceleration, b.vecAcceleration) && q(a.qRotation, b.qRotation) && v(a.vecAngularVelocity, b.vecAngularVelocity) &&
		v(a.vecAngularAcceleration, b.vecAngularAcceleration) && a.result == b.result && a.poseIsValid == b.poseIsValid &&
		a.willDriftInYaw == b.willDriftInYaw && a.shouldApplyHeadModel == b.shouldApplyHeadModel && a.deviceIsConnected == b.deviceIsConnected;
}

static const uint32_t Headset = 0, HeadTracker = 3, Controller = 5, SlamController = 7, HipTracker = 9, Station1 = 10, Station2 = 11;

// One SteamVR session with a freshly loaded driver.
struct Session
{
	FakeSteamVR steamvr;
	std::unique_ptr<DriverHost> driver;

	enum Files { Fresh, KeepFiles }; // KeepFiles: what the previous session saved is still there
	explicit Session(Files files = Fresh)
	{
		std::error_code ec;
		if (files == Fresh) std::filesystem::remove_all(fakeAppData / BRAND_APPDATA_DIR, ec);
		qlhs::Reset();
		fakeTicks += 1000000;
		vr::CleanupDriverContext(); // forget the previous session's SteamVR
		driver = std::make_unique<DriverHost>();
		if (driver->Init(&steamvr) != vr::VRInitError_None)
		{
			std::printf("FAIL driver did not initialise\n");
			std::exit(1);
		}
	}

	// What SteamVR receives for this pose. Whoever owns the poses, it must be delivered exactly once.
	bool Send(uint32_t id, const vr::DriverPose_t& in, vr::DriverPose_t& out)
	{
		int delivered = 0;
		driver->DeliverDevicePose(id, in, [&](const vr::DriverPose_t& p) { out = p; ++delivered; });
		if (delivered != 1) expect(false, "every pose is delivered exactly once");
		return delivered == 1;
	}
	bool Untouched(uint32_t id, const vr::DriverPose_t& in) { vr::DriverPose_t out = {}; return Send(id, in, out) && Identical(in, out); }
	// Where the device ends up; NaN, which fails every check, if nothing is delivered.
	Rigid World(uint32_t id, const vr::DriverPose_t& in)
	{
		vr::DriverPose_t out = {};
		if (Send(id, in, out)) return WorldOf(out);
		return { Quaterniond::Identity(), Vector3d::Constant(std::numeric_limits<double>::quiet_NaN()) };
	}

	void Calibrate(uint32_t id, const Rigid& calibration, double scale = 1.0)
	{
		driver->SetDeviceTransform(protocol::SetDeviceTransform(id, true, ToVr(calibration.t), ToVr(calibration.r), scale));
	}
	// Without latency compensation, unless asked for, so a device's position doesn't depend on a learned predictor.
	void Filters(double smoothing, double latencyCompensation = 0.0)
	{
		protocol::SetOneEuro c{};
		c.head = { 5.0, 0.8, 1.0 };
		c.drift = { 3.0, 1.3, 0.6 };
		c.deviceSmoothing = smoothing;
		c.latencyCompensation = latencyCompensation;
		driver->SetOneEuro(c);
	}
	protocol::DriverStatus Status() { protocol::DriverStatus s{}; driver->GetStatus(s); return s; }
};

static const Rigid SomeCalibration = { Turn(35, 2, -1), Vector3d(0.4, -0.1, 1.3) };
static const Rigid LighthouseDriver = { Turn(-70, 1, 3), Vector3d(1.0, 2.0, -0.5) };
static const Rigid SomePose = { Turn(20, -30, 10), Vector3d(0.6, 1.1, -0.8) };

// A room with the headset's own tracking (SLAM) and lighthouse side by side, and a person moving in it.
// "Room" is headset space before any recenter. Lighthouse reports everything through `calibration`, plus
// `drift`: how far the two spaces have moved apart since the calibration.
struct Room
{
	Rigid calibration = SomeCalibration;                              // lighthouse -> calibrated space
	Rigid drift = { Turn(4), Vector3d(0.05, 0.02, -0.08) };           // room -> calibrated space
	double headsetScale = 1.01;                                       // headset space reports distances this much too long
	Rigid mount = { Turn(80, 10, -5), Vector3d(-0.04, 0.0, 0.085) };  // headset relative to the head tracker
	Rigid recenter;                                                   // room -> what the headset reports
	bool recenterHidden = false;                                      // in its poses, not in its driver-to-world transform
	Rigid controller = { Turn(50, 20, 5), Vector3d(0.3, 1.2, -0.4) }; // in the room, as the headset would report it

	// A calm look-around, slow enough for the driver to trust.
	static Rigid Head(double t)
	{
		return { Turn(25 * std::sin(0.8 * t), 12 * std::sin(1.1 * t + 0.3), 8 * std::sin(0.7 * t)),
			Vector3d(0.15 * std::sin(0.6 * t), 1.65 + 0.03 * std::sin(0.9 * t), 0.15 * std::cos(0.5 * t)) };
	}
	Rigid Calibrated(const Rigid& room) const { return drift * Rigid{ room.r, Vector3d(room.t / headsetScale) }; }
	Rigid Lighthouse(const Rigid& room) const { return calibration.inverse() * Calibrated(room); }
	Rigid Tracker(double t) const { return calibration.inverse() * Calibrated(Head(t)) * mount.inverse(); }

	// Linear and angular velocity along a path, in the space the path is in.
	template<class Path>
	static void SetVelocity(vr::DriverPose_t& p, Path path, double t)
	{
		const double h = 1e-4;
		const Rigid a = path(t - h), b = path(t + h);
		const Eigen::AngleAxisd turn(Quaterniond(b.r * a.r.conjugate()));
		for (int i = 0; i < 3; ++i)
		{
			p.vecVelocity[i] = (b.t[i] - a.t[i]) / (2 * h);
			p.vecAngularVelocity[i] = turn.axis()[i] * turn.angle() / (2 * h);
		}
	}
	vr::DriverPose_t HeadsetPose(double t) const
	{
		const Rigid driverToWorld = recenterHidden ? Rigid{} : recenter;
		const Rigid inDriver = driverToWorld.inverse() * recenter;
		vr::DriverPose_t p = MakePose(recenter * Head(t), driverToWorld);
		SetVelocity(p, [&](double at) { return inDriver * Head(at); }, t);
		return p;
	}
	vr::DriverPose_t TrackerPose(double t) const
	{
		vr::DriverPose_t p = MakePose(Tracker(t));
		SetVelocity(p, [this](double at) { return Tracker(at); }, t);
		return p;
	}
	// On the hip, turning with the head.
	vr::DriverPose_t HipPose(double t) const
	{
		const Quaterniond facing = Turn(25 * std::sin(0.8 * t));
		return MakePose(Lighthouse({ facing, Vector3d(Head(t).t + facing * Vector3d(0.02, -0.65, 0.08)) }), LighthouseDriver);
	}
	vr::DriverPose_t ControllerPose() const { return MakePose(Lighthouse(controller), LighthouseDriver); }
	// Where the controller belongs in the headset's current space.
	Rigid ControllerTruth() const { return recenter * controller; }
};

static protocol::SetHmdTracker TrackerCommand(const Room& room, bool follow, uint32_t tracker = HeadTracker)
{
	protocol::SetHmdTracker c{};
	c.hmdID = Headset;
	c.trackerID = tracker;
	c.enabled = true;
	c.slamFallback = true;
	c.predictionTime = 1.0f;
	c.offsetRotation = ToVr(room.mount.r);
	c.offsetTranslation = ToVr(room.mount.t);
	c.calibrationRotation = ToVr(room.calibration.r);
	c.calibrationTranslation = ToVr(room.calibration.t);
	c.calibrationScale = 1.0;
	c.hmdScale = room.headsetScale;
	c.followSlamHmd = follow;
	c.stayHipID = vr::k_unTrackedDeviceIndexInvalid;
	return c;
}

// Plays a Room into a Session, 90 frames a second.
struct Play
{
	Session& s;
	Room& room;
	double t = 0.0;
	bool still = false; // the person stops moving
	vr::ETrackingResult trackerResult = vr::TrackingResult_Running_OK;
	bool headsetUntouched = true;
	bool headsetAsleep = false, hipTracker = false;
	bool allGood = true;
	vr::DriverPose_t headOut = {}, trackerOut = {}, controllerOut = {};
	double worstMm = 0.0, worstDeg = 0.0; // controller error against the truth, over the last Run

	void Send(uint32_t id, const vr::DriverPose_t& in, vr::DriverPose_t& out)
	{
		const bool delivered = s.Send(id, in, out);
		const Rigid world = WorldOf(out);
		if ((delivered && world.t.allFinite() && world.r.coeffs().allFinite()) || !allGood) return;
		allGood = false; // report it once
		expect(false, delivered ? "every pose is finite" : "every pose is delivered exactly once");
	}
	void Frame()
	{
		fakeTicks += 11111;
		if (!still) t += 0.011111;
		vr::DriverPose_t tracker = room.TrackerPose(t), head = room.HeadsetPose(t);
		if (still)
			for (int i = 0; i < 3; ++i)
				tracker.vecVelocity[i] = tracker.vecAngularVelocity[i] = head.vecVelocity[i] = head.vecAngularVelocity[i] = 0.0;
		tracker.result = trackerResult;
		auto& raw = s.steamvr.rawPoses[HeadTracker];
		raw = {};
		const Rigid world = WorldOf(tracker);
		const Eigen::Matrix3d m = world.r.toRotationMatrix();
		for (int i = 0; i < 3; ++i)
		{
			for (int j = 0; j < 3; ++j) raw.mDeviceToAbsoluteTracking.m[i][j] = (float)m(i, j);
			raw.mDeviceToAbsoluteTracking.m[i][3] = (float)world.t[i];
			raw.vVelocity.v[i] = (float)tracker.vecVelocity[i];
			raw.vAngularVelocity.v[i] = (float)tracker.vecAngularVelocity[i];
		}
		raw.eTrackingResult = trackerResult;
		raw.bDeviceIsConnected = true;
		raw.bPoseIsValid = true;

		Send(HeadTracker, tracker, trackerOut);
		vr::DriverPose_t hipOut = {};
		if (hipTracker) Send(HipTracker, room.HipPose(t), hipOut);
		if (!headsetAsleep)
		{
			Send(Headset, head, headOut);
			headsetUntouched = headsetUntouched && Identical(head, headOut);
		}
		Send(Controller, room.ControllerPose(), controllerOut);
		worstMm = Worse(worstMm, DistanceMm(WorldOf(controllerOut), room.ControllerTruth()));
		worstDeg = Worse(worstDeg, AngleDeg(WorldOf(controllerOut), room.ControllerTruth()));
	}
	void Run(double seconds)
	{
		worstMm = worstDeg = 0.0;
		for (int i = 0; i < (int)(seconds * 90); ++i) Frame();
	}
};

static void StartAlignment(Session& s, const Room& room, bool follow)
{
	s.Filters(0);
	s.Calibrate(HeadTracker, room.calibration);
	s.Calibrate(Controller, room.calibration);
	s.driver->SetHmdTracker(TrackerCommand(room, follow));
}

// --- Tests ---

static void TestTransforms()
{
	section("without a calibration every pose passes through untouched");
	{
		Session s;
		expect(s.Untouched(Headset, MakePose(SomePose)), "headset");
		expect(s.Untouched(Controller, MakePose(SomePose, LighthouseDriver)), "lighthouse device");
		expect(s.Untouched(vr::k_unMaxTrackedDeviceCount, MakePose(SomePose)), "device index out of range");
	}

	section("a calibration moves only the device it is set for");
	{
		Session s;
		s.Filters(0);
		s.Calibrate(Controller, SomeCalibration);
		const vr::DriverPose_t in = MakePose(SomePose, LighthouseDriver);
		const Rigid want = SomeCalibration * SomePose;
		below("position error (mm)", DistanceMm(s.World(Controller, in), want), 1e-6);
		below("rotation error (deg)", AngleDeg(s.World(Controller, in), want), 1e-5);
		expect(s.Untouched(Headset, in) && s.Untouched(Controller + 1, in), "others untouched");

		// Scale applies to the driver's own position, not to its driver-to-world offset.
		s.driver->SetDeviceTransform(protocol::SetDeviceTransform(Controller, true, 1.1));
		const Rigid local = LighthouseDriver.inverse() * SomePose;
		const Rigid scaled = SomeCalibration * LighthouseDriver * Rigid{ local.r, Vector3d(local.t * 1.1) };
		below("scale alone can be updated (mm)", DistanceMm(s.World(Controller, in), scaled), 1e-6);

		s.driver->SetDeviceTransform(protocol::SetDeviceTransform(Controller, false));
		expect(s.Untouched(Controller, in), "untouched again once disabled");
		s.driver->SetDeviceTransform(protocol::SetDeviceTransform(Controller, true));
		below("enabling again reuses the stored transform (mm)", DistanceMm(s.World(Controller, in), scaled), 1e-6);
		s.driver->SetDeviceTransform(protocol::SetDeviceTransform(vr::k_unMaxTrackedDeviceCount, true, ToVr(SomeCalibration.t)));
		expect(s.Untouched(Headset, in), "a command for an out of range device is ignored");
	}
}

static void TestOwners()
{
	using alignment::Owner;
	const vr::DriverPose_t in = MakePose(SomePose, LighthouseDriver);

	section("one owner per pose: cameras");
	{
		Session s;
		s.Filters(0);
		s.Calibrate(Controller, SomeCalibration);
		s.World(Controller, in);
		qlhs::owner = Owner::Camera;
		vr::DriverPose_t want = in;
		want.vecWorldFromDriverTranslation[1] += 10.0;
		vr::DriverPose_t out = {};
		expect(s.Send(Controller, in, out) && Identical(out, want), "only the camera engine's change reaches SteamVR");
		expect(s.Status().alignmentOwner == protocol::AlignmentOwner::Camera, "status says so");
		s.Calibrate(Controller, SomeCalibration);
		expect(s.Send(Controller, in, out) && Identical(out, want), "a calibration sent meanwhile isn't applied");
		qlhs::owner = Owner::Lighthouse;
		expect(s.Untouched(Controller, in), "handing back clears the calibration until the overlay sends it again");
		s.Calibrate(Controller, SomeCalibration);
		below("which then applies (mm)", DistanceMm(s.World(Controller, in), SomeCalibration * SomePose), 1e-6);
	}

	section("a calibration sent before the first pose after a hand-over");
	for (Owner before : { Owner::Camera, Owner::Nobody })
	{
		Session s;
		s.Filters(0);
		qlhs::owner = before;
		s.World(Controller, in);
		qlhs::owner = Owner::Lighthouse;
		s.Calibrate(Controller, SomeCalibration);
		below("applies from that pose on (mm)", DistanceMm(s.World(Controller, in), SomeCalibration * SomePose), 1e-6);
	}
	{
		Session s;
		s.Filters(0);
		s.Calibrate(Controller, SomeCalibration);
		s.Calibrate(HipTracker, SomeCalibration);
		s.World(Controller, in);
		qlhs::owner = Owner::Camera;
		s.World(Controller, in);
		qlhs::owner = Owner::Lighthouse;
		s.Calibrate(Controller, SomeCalibration);
		expect(s.Untouched(HipTracker, in), "but one from before the hand-over is still dropped");
	}
	{
		Session s;
		Room room;
		qlhs::owner = Owner::Camera;
		s.World(Controller, in);
		qlhs::owner = Owner::Lighthouse;
		StartAlignment(s, room, true);
		Play play{ s, room };
		play.Run(3);
		expect(s.Status().driftValid, "follow mode sent then starts too");
	}

	section("one owner per pose: nobody, or another driver");
	for (Owner owner : { Owner::Nobody, Owner::External })
	{
		Session s;
		s.Calibrate(Controller, SomeCalibration);
		s.World(Controller, in);
		qlhs::owner = owner;
		qlhs::poseCalls = 0;
		expect(s.Untouched(Controller, in) && s.Untouched(Headset, in), owner == Owner::Nobody ? "nobody: untouched" : "external: untouched");
		if (owner == Owner::External) expect(qlhs::poseCalls == 0, "external: the camera engine doesn't see the pose either");
	}

	// The overlay keeps sending its settings whoever owns the poses.
	section("one owner per pose: filters, latency compensation and head tracker modes are lighthouse calibration's");
	for (Owner owner : { Owner::Camera, Owner::Nobody, Owner::External })
		for (bool follow : { false, true })
		{
			Session s;
			Room room;
			auto send = [&] {
				StartAlignment(s, room, follow);
				s.Calibrate(HipTracker, room.calibration);
				protocol::SetHmdTracker tracker = TrackerCommand(room, follow);
				tracker.hideHeadTracker = true;
				s.driver->SetHmdTracker(tracker);
				protocol::SetOneEuro c{};
				c.headEnabled = true;
				c.head = { 1.5, 0.4, 0.7 };
				c.deviceSmoothing = c.latencyCompensation = 100.0;
				s.driver->SetOneEuro(c);
			};
			Play play{ s, room };
			auto asReported = [&](vr::DriverPose_t reported, const vr::DriverPose_t& out) {
				if (owner == Owner::Camera) reported.vecWorldFromDriverTranslation[1] += 10.0;
				return Identical(out, reported);
			};
			send();
			play.Run(2);
			const bool changedBefore = !asReported(room.TrackerPose(play.t), play.trackerOut);
			qlhs::owner = owner;
			play.Frame();
			send();
			bool same = true;
			for (int i = 0; i < 90; ++i)
			{
				play.Frame();
				// Latency compensation leaves slow motion alone, and the others here are slow: this one does 0.9 m/s.
				vr::DriverPose_t fast = MakePose({ Quaterniond::Identity(), Vector3d(0.01 * i, 1.2, -0.4) }), fastOut = {};
				fast.vecVelocity[0] = 0.9;
				same = same && s.Send(HipTracker, fast, fastOut) && asReported(fast, fastOut);
				same = same && asReported(room.TrackerPose(play.t), play.trackerOut) && asReported(room.HeadsetPose(play.t), play.headOut)
					&& asReported(room.ControllerPose(), play.controllerOut);
			}
			const std::string what = std::string(owner == Owner::Camera ? "cameras" : owner == Owner::Nobody ? "nobody" : "another driver") +
				(follow ? ", follow mode sent" : ", override mode sent") + ": none of it reaches SteamVR";
			expect(changedBefore && same, what.c_str());
		}

	section("follow mode doesn't outlive a hand-over");
	{
		Session s;
		Room room;
		StartAlignment(s, room, true);
		Play play{ s, room };
		play.Run(3);
		expect(s.Status().driftValid && s.Status().refinementValid, "aligned before");
		qlhs::owner = Owner::Camera;
		const protocol::DriverStatus st = s.Status();
		expect(!st.driftValid && !st.refinementValid, "status: no alignment left, even before the next pose");
		play.Frame();
		qlhs::owner = Owner::Lighthouse;
		play.Frame();
		expect(!s.Status().driftValid, "alignment dropped after");
		expect(Identical(play.controllerOut, room.ControllerPose()), "controller untouched after");
		expect(Identical(play.trackerOut, room.TrackerPose(play.t)), "head tracker untouched after");
	}

	section("a different headset stops alignment until its profile arrives");
	{
		Session s;
		s.Filters(0);
		s.Calibrate(Controller, SomeCalibration);
		s.World(Controller, in);
		s.steamvr.serial = "HEADSET-B";
		qlhs::poseCalls = 0;
		expect(s.Untouched(Controller, in), "calibration dropped");
		expect(s.Untouched(Headset, in) && s.Untouched(Station1, in), "headset and base station poses still arrive, untouched");
		expect(qlhs::poseCalls == 0, "the camera engine doesn't see any of them");
		s.Calibrate(Controller, SomeCalibration);
		expect(s.Untouched(Controller, in), "still off if only the calibration is sent");
		protocol::AlignmentPolicy policy{};
		strcpy_s(policy.serial, "HEADSET-A");
		policy.method = protocol::AlignmentMethod::SpaceSync;
		s.driver->SetAlignmentPolicy(policy);
		expect(s.Untouched(Controller, in) && qlhs::method == alignment::Method::Automatic, "a policy for the old headset is ignored");
		strcpy_s(policy.serial, "HEADSET-B");
		s.driver->SetAlignmentPolicy(policy);
		expect(qlhs::method == alignment::Method::Lighthouse, "a policy for the new headset is accepted");
		s.World(Controller, in);
		s.Calibrate(Controller, SomeCalibration);
		below("and its calibration applies (mm)", DistanceMm(s.World(Controller, in), SomeCalibration * SomePose), 1e-6);

		// The overlay can be faster than the next pose. The owner then never changes, only the headset does.
		s.steamvr.serial = "HEADSET-C";
		strcpy_s(policy.serial, "HEADSET-C");
		s.driver->SetAlignmentPolicy(policy);
		expect(s.Untouched(Controller, in), "dropped too if the new policy arrives before the first pose");

		s.steamvr.serial = "HEADSET-D";
		strcpy_s(policy.serial, "HEADSET-D");
		s.driver->SetAlignmentPolicy(policy);
		s.Calibrate(Controller, SomeCalibration);
		below("but not the new headset's calibration, sent before that pose as well (mm)", DistanceMm(s.World(Controller, in), SomeCalibration * SomePose), 1e-6);
	}

	section("a policy's serial ends at its first NUL");
	{
		Session s;
		protocol::AlignmentPolicy policy{};
		policy.method = protocol::AlignmentMethod::Cameras;
		std::memset(policy.serial, 'X', sizeof policy.serial);
		s.driver->SetAlignmentPolicy(policy);
		expect(qlhs::method == alignment::Method::Automatic, "one with no NUL is refused");
		std::memset(policy.serial, 0xFE, sizeof policy.serial); // what debug builds of strncpy_s leave after the NUL
		std::memcpy(policy.serial, "HEADSET-A", sizeof "HEADSET-A");
		s.driver->SetAlignmentPolicy(policy);
		expect(qlhs::method == alignment::Method::Cameras, "one with filler after the NUL is accepted");
	}

	section("after shutdown poses pass through untouched");
	{
		Session s;
		s.Calibrate(Controller, SomeCalibration);
		s.World(Controller, in);
		s.driver->Cleanup();
		expect(s.Untouched(Controller, in), "calibrated device");
		expect(s.Untouched(Headset, in), "headset");
	}

	section("a device index past SteamVR's limit");
	{
		Session s;
		expect(s.Untouched(vr::k_unMaxTrackedDeviceCount, in), "passes through untouched");
	}
}

static void TestFollowMode()
{
	section("follow mode: lighthouse devices follow the headset's space");
	Session s;
	Room room;
	StartAlignment(s, room, true);
	Play play{ s, room };
	play.Run(5);
	play.Run(5);
	below("controller position error (mm)", play.worstMm, 3.0);
	below("controller rotation error (deg)", play.worstDeg, 0.1);
	expect(play.headsetUntouched, "the headset's own pose is never changed");
	const protocol::DriverStatus st = s.Status();
	expect(st.driftValid && st.refinementValid && st.alignmentOwner == protocol::AlignmentOwner::SpaceSync, "status: aligned");
	{
		const vr::DriverPose_t slam = MakePose(SomePose);
		s.driver->SetSlamSync({ SlamController, true });
		expect(s.Untouched(SlamController, slam), "the headset's own controllers are never changed");
	}

	section("follow mode: a recenter is carried over in the same frame");
	room.recenter = { Turn(70), Vector3d(0.8, 0.0, -0.6) };
	play.Frame();
	below("controller position error (mm)", DistanceMm(WorldOf(play.controllerOut), room.ControllerTruth()), 3.0);
	below("controller rotation error (deg)", AngleDeg(WorldOf(play.controllerOut), room.ControllerTruth()), 0.1);
	play.Run(5);
	below("and stays right (mm)", play.worstMm, 3.0);

	section("follow mode: losing the head tracker holds the alignment");
	play.trackerResult = vr::TrackingResult_Running_OutOfRange;
	play.Run(5);
	below("controller position error (mm)", play.worstMm, 3.0);
	expect(play.headsetUntouched, "headset still untouched");
	play.trackerResult = vr::TrackingResult_Running_OK;
	play.Run(5);
	below("and after it is back (mm)", play.worstMm, 3.0);

	section("follow mode: the head tracker can be hidden");
	below("shown on the head by default (mm)", DistanceMm(WorldOf(play.trackerOut), room.recenter * Room::Head(play.t) * room.mount.inverse()), 10.0);
	protocol::SetHmdTracker hide = TrackerCommand(room, true);
	hide.hideHeadTracker = true;
	s.driver->SetHmdTracker(hide);
	play.Run(3);
	below("parked far above (mm from 9001 m up)", (WorldOf(play.trackerOut).t - Vector3d(0, 9001, 0)).norm() * 1000, 1e-3);
	expect(FromVr(play.trackerOut.vecVelocity).isZero() && FromVr(play.trackerOut.vecAngularVelocity).isZero(), "and not moving");
	below("the alignment still uses it (mm)", play.worstMm, 3.0);
}

static void TestFollowWithoutTracker()
{
	section("follow mode without a head tracker: static until a recenter");
	Session s;
	Room room;
	room.drift = {};
	s.Filters(0);
	s.Calibrate(Controller, room.calibration);
	const protocol::SetHmdTracker on = TrackerCommand(room, true, vr::k_unTrackedDeviceIndexInvalid);
	s.driver->SetHmdTracker(on);
	Play play{ s, room };
	play.Run(2);
	below("controller position error (mm)", play.worstMm, 1e-6);
	room.recenter = { Turn(-40), Vector3d(0.5, 0.0, 0.3) };
	play.Run(2);
	below("recenter carried over (mm)", play.worstMm, 1e-6);
	expect(play.headsetUntouched, "headset untouched");

	protocol::SetHmdTracker off{};
	s.driver->SetHmdTracker(off);
	s.driver->SetHmdTracker(on);
	play.Run(1);
	below("turning it off and on keeps the recenter (mm)", play.worstMm, 1e-6);

	s.driver->SetHmdTracker(off);
	s.Calibrate(HeadTracker, room.calibration);
	s.driver->SetHmdTracker(TrackerCommand(room, true));
	room.drift = { Turn(6), Vector3d(0.1, 0.0, 0.1) };
	play.Run(3);
	room.drift = {};
	s.driver->SetHmdTracker(off);
	s.driver->SetHmdTracker(on);
	play.Run(1);
	below("so does using a head tracker in between (mm)", play.worstMm, 1e-6);

	s.driver->SetHmdTracker(off);
	protocol::SetHmdTracker changed = on;
	changed.calibrationTranslation.v[0] += 0.1;
	s.driver->SetHmdTracker(changed);
	vr::DriverPose_t out = {};
	s.Send(Controller, room.ControllerPose(), out);
	below("a new calibration forgets it (mm)", DistanceMm(WorldOf(out), room.controller), 1e-6);
}

static void StartStayAligned(Session& s, const Room& room, uint32_t hip)
{
	s.Filters(0);
	s.Calibrate(Controller, room.calibration);
	s.Calibrate(HipTracker, room.calibration);
	protocol::SetHmdTracker c = TrackerCommand(room, true, vr::k_unTrackedDeviceIndexInvalid);
	c.stayAligned = true;
	c.stayHipID = hip;
	s.driver->SetHmdTracker(c);
}

static void TestStayAligned()
{
	const Rigid turned = { Turn(70), Vector3d(0.8, 0.0, -0.6) };

	section("Stay Aligned: a recenter that only shows in the headset's poses");
	{
		Session s;
		Room room;
		room.drift = {};
		room.recenterHidden = true;
		StartStayAligned(s, room, vr::k_unTrackedDeviceIndexInvalid);
		Play play{ s, room };
		play.Run(3);
		below("controller position error before (mm)", play.worstMm, 1e-6);
		room.recenter = turned;
		play.Run(0.3);
		play.Run(3);
		below("carried over within 0.3 s (mm)", play.worstMm, 5.0);
		below("rotation (deg)", play.worstDeg, 0.1);
		expect(play.headsetUntouched, "headset untouched");
		const protocol::DriverStatus st = s.Status();
		expect(st.stayActive && !st.stayHipFound && st.stayRecenters == 1 && st.stayHeld == 0, "status: one recenter followed");
	}
	{
		Session s;
		Room room;
		room.drift = {};
		room.recenterHidden = true;
		StartStayAligned(s, room, vr::k_unTrackedDeviceIndexInvalid);
		s.driver->SetHmdTracker(TrackerCommand(room, true, vr::k_unTrackedDeviceIndexInvalid));
		Play play{ s, room };
		play.Run(3);
		room.recenter = turned;
		play.Run(3);
		below("with Stay Aligned off devices stay where they were (mm)", DistanceMm(WorldOf(play.controllerOut), room.controller), 1e-6);
		expect(!s.Status().stayActive, "status: off");
	}

	section("Stay Aligned: a small tracking hiccup isn't followed");
	{
		Session s;
		Room room;
		room.drift = {};
		room.recenterHidden = true;
		StartStayAligned(s, room, vr::k_unTrackedDeviceIndexInvalid);
		Play play{ s, room };
		play.Run(2);
		room.recenter = { Turn(2), Vector3d(0.03, 0.0, 0.01) };
		play.Run(3);
		below("devices stay where they were (mm)", DistanceMm(WorldOf(play.controllerOut), room.controller), 1e-6);
		const protocol::DriverStatus st = s.Status();
		expect(st.stayRecenters == 0 && st.stayHeld == 1, "status: one hiccup held");
	}

	section("Stay Aligned: a hip tracker corrects slow drift");
	Session s;
	Room room;
	room.drift = {};
	room.recenterHidden = true;
	StartStayAligned(s, room, HipTracker);
	Play play{ s, room };
	play.hipTracker = true;
	play.Run(30);
	expect(s.Status().stayHipFound && !s.Status().stayBodyReady, "still learning the body after 30 s");
	play.Run(35);
	expect(s.Status().stayBodyReady, "done after a minute of standing");
	below("controller position error so far (mm)", play.worstMm, 5.0);
	for (int i = 0; i < 120; ++i)
	{
		room.drift.t += Vector3d(0.04, 0.0, -0.03) / 120.0; // 5 cm in two minutes
		play.Run(1);
	}
	play.Run(60);
	play.Run(1);
	below("5 cm of drift mostly removed (mm)", play.worstMm, 10.0);
	expect(play.headsetUntouched, "headset untouched");
	const double corrected = play.worstMm;

	section("Stay Aligned: the correction survives a recenter");
	room.recenterHidden = false;
	room.recenter = { Turn(-50), Vector3d(0.3, 0.0, 0.4) };
	play.Run(1);
	below("change in controller position error (mm)", std::fabs(play.worstMm - corrected), 2.0);

	section("Stay Aligned: the headset wakes up somewhere else");
	play.headsetAsleep = true;
	play.Run(5);
	play.headsetAsleep = false;
	room.recenterHidden = true;
	room.recenter = { Turn(120), Vector3d(-0.7, 0.0, 0.5) };
	play.Run(1);
	expect(s.Status().stayRescuing, "checks the alignment against the hip tracker");
	play.Run(5);
	play.Run(1);
	expect(s.Status().stayRescues == 1, "re-aligned once");
	below("controller position error (mm)", play.worstMm, 5.0);
	below("controller rotation error (deg)", play.worstDeg, 0.2);
	expect(play.headsetUntouched, "headset untouched");
}

// Two base stations that never move, and where SteamVR believes they are. Lighthouse devices report relative to
// one of them, so when SteamVR changes its mind about a station, the devices it sees jump.
struct Stations
{
	Session& s;
	Rigid real[2] = { { Turn(30, -20, 2), Vector3d(2.0, 2.3, 1.5) }, { Turn(-140, -25, -3), Vector3d(-2.0, 2.2, -1.5) } };
	Rigid believed[2] = { real[0], real[1] };

	explicit Stations(Session& session) : s(session)
	{
		s.steamvr.lighthouse = {
			{ Controller, { "LHR-1", vr::TrackedDeviceClass_Controller } },
			{ HipTracker, { "LHR-2", vr::TrackedDeviceClass_GenericTracker } },
			{ Station1, { "LHB-1", vr::TrackedDeviceClass_TrackingReference } },
			{ Station2, { "LHB-2", vr::TrackedDeviceClass_TrackingReference } },
		};
		s.Filters(0);
		s.Calibrate(Controller, SomeCalibration);
		s.Calibrate(HipTracker, SomeCalibration);
	}
	vr::DriverPose_t Reported(const Rigid& device, int station) const
	{
		return MakePose(believed[station] * real[station].inverse() * device, believed[station]);
	}
	// One frame with the controller really at `device`, seen by `station`. Returns where it comes out.
	Rigid Frame(const Rigid& device, int station)
	{
		fakeTicks += 11111;
		stationsUntouched = stationsUntouched && s.Untouched(Station1, MakePose(believed[0])) && s.Untouched(Station2, MakePose(believed[1]));
		// Keeps the other station in use, so a calibration locks both.
		s.World(HipTracker, Reported(device, 1));
		return s.World(Controller, Reported(device, station));
	}
	bool stationsUntouched = true;
};

static void SamePlace(const char* what, const Rigid& got, const Rigid& want, double limitMm = 1e-6)
{
	below(what, DistanceMm(got, want), limitMm);
	below("  rotation (deg)", AngleDeg(got, want), 1e-5);
}

static void TestBaseStationLock()
{
	const Rigid moved = { Turn(1), Vector3d(0.05, 0.01, -0.02) };
	const Rigid held = SomeCalibration * SomePose, jumped = SomeCalibration * moved * SomePose; // 48 mm and 1 degree apart
	const protocol::SetUniverseLock on = { true, false, 0 }, calibrated = { true, false, 1 }, calibrating = { true, true, 0 };

	section("Lock Base Stations: off");
	{
		Session s;
		Stations room(s);
		room.Frame(SomePose, 0);
		room.believed[0] = moved * room.believed[0];
		SamePlace("devices jump along when SteamVR moves a station (mm)", room.Frame(SomePose, 0), jumped);
		expect(s.Status().lockState == 0, "status: off");
	}

	section("Lock Base Stations: on");
	{
		Session s;
		Stations room(s);
		s.driver->SetUniverseLock(on);
		room.Frame(SomePose, 0);
		expect(s.Status().lockState == 1, "status: nothing locked before a calibration");
		s.driver->SetUniverseLock(calibrated);
		SamePlace("a calibration doesn't move anything (mm)", room.Frame(SomePose, 0), held);
		expect(s.Status().lockState == 2 && s.Status().lockBases == 2, "status: both stations locked");

		room.believed[0] = moved * room.believed[0];
		SamePlace("SteamVR moving a station doesn't move devices (mm)", room.Frame(SomePose, 0), held);
		const protocol::DriverStatus st = s.Status();
		expect(st.lockHeldJumps == 1 && std::fabs(st.lockLargestHeldM * 1000.0 - DistanceMm(jumped, held)) < 1e-6, "status: one jump held");
		SamePlace("nor does being seen by the other station (mm)", room.Frame(SomePose, 1), held);
		SamePlace("and back (mm)", room.Frame(SomePose, 0), held);
		const Rigid elsewhere = { Turn(-60, 10, 0), Vector3d(-0.5, 0.9, 0.7) };
		SamePlace("holds wherever the device goes (mm)", room.Frame(elsewhere, 0), SomeCalibration * elsewhere);
		vr::DriverPose_t lost = room.Reported(SomePose, 0);
		lost.poseIsValid = false;
		SamePlace("and while a device isn't tracked (mm)", s.World(Controller, lost), held);
		expect(room.stationsUntouched, "the stations' own poses are untouched");

		s.driver->SetUniverseLock(calibrating);
		SamePlace("paused while calibrating: devices jump along (mm)", room.Frame(SomePose, 0), jumped);
		expect(s.Status().lockState == 3, "status: paused");
		s.driver->SetUniverseLock(on);
		SamePlace("the same reference after a calibration that wasn't saved (mm)", room.Frame(SomePose, 0), held);

		qlhs::owner = alignment::Owner::Camera;
		vr::DriverPose_t out = {}, want = room.Reported(SomePose, 0);
		want.vecWorldFromDriverTranslation[1] += 10.0;
		expect(s.Send(Controller, room.Reported(SomePose, 0), out) && Identical(out, want), "doesn't touch poses the cameras own");
		qlhs::owner = alignment::Owner::Lighthouse;
		room.Frame(SomePose, 0);
		s.Calibrate(Controller, SomeCalibration);
		SamePlace("holds again after they hand back (mm)", room.Frame(SomePose, 0), held);
	}
	{
		Session s(Session::KeepFiles);
		Stations room(s);
		room.believed[0] = moved * room.believed[0];
		s.driver->SetUniverseLock(on);
		SamePlace("survives a SteamVR restart (mm)", room.Frame(SomePose, 0), held, 1e-3);
		expect(s.Status().lockBases == 2, "status: both stations loaded");
	}

	// Real stations report only when their pose changes, which can be minutes apart. So these report once, unlike in Frame.
	auto reportStations = [](Session& s, const Stations& room) {
		s.World(Station1, MakePose(room.believed[0]));
		s.World(Station2, MakePose(room.believed[1]));
	};
	auto devicesOnly = [](Session& s, const Stations& room) {
		fakeTicks += 11111;
		s.World(HipTracker, room.Reported(SomePose, 1));
		return s.World(Controller, room.Reported(SomePose, 0));
	};
	auto calibrate = [](Session& s) {
		s.Calibrate(Controller, SomeCalibration);
		s.Calibrate(HipTracker, SomeCalibration);
	};

	section("Lock Base Stations: stations that stay silent after a hand-over");
	for (alignment::Owner other : { alignment::Owner::Camera, alignment::Owner::Nobody })
	{
		Session s;
		Stations room(s);
		s.driver->SetUniverseLock(on);
		reportStations(s, room);
		devicesOnly(s, room);
		s.driver->SetUniverseLock(calibrated);
		devicesOnly(s, room);
		qlhs::owner = other;
		devicesOnly(s, room);
		// SteamVR moves a station while the lock isn't in charge. This is the only time it says so.
		room.believed[0] = moved * room.believed[0];
		s.World(Station1, MakePose(room.believed[0]));
		qlhs::owner = alignment::Owner::Lighthouse;
		calibrate(s);
		SamePlace("still held, though a station moved meanwhile (mm)", devicesOnly(s, room), held);
		s.driver->SetUniverseLock(calibrated);
		expect(s.Status().lockBases == 2, "a calibration then locks both stations");
	}
	{
		Session s;
		Stations room(s);
		s.driver->SetUniverseLock(on);
		reportStations(s, room);
		devicesOnly(s, room);
		s.steamvr.serial = "HEADSET-B";
		devicesOnly(s, room);
		protocol::AlignmentPolicy policy{};
		strcpy_s(policy.serial, "HEADSET-B");
		s.driver->SetAlignmentPolicy(policy);
		calibrate(s);
		devicesOnly(s, room);
		s.driver->SetUniverseLock(calibrated);
		expect(s.Status().lockBases == 2, "nor does a different headset make it forget them");
	}

	section("Lock Base Stations: a calibration before the stations have reported");
	{
		Session s;
		Stations room(s);
		s.driver->SetUniverseLock(on);
		devicesOnly(s, room);
		s.driver->SetUniverseLock(calibrated);
		SamePlace("moves nothing (mm)", devicesOnly(s, room), held);
		expect(s.Status().lockState == 1, "status: nothing locked yet");
		reportStations(s, room);
		SamePlace("nor do the stations reporting (mm)", devicesOnly(s, room), held);
		expect(s.Status().lockState == 2 && s.Status().lockBases == 2, "status: both locked once they have");
		room.believed[0] = moved * room.believed[0];
		reportStations(s, room);
		SamePlace("then holds (mm)", devicesOnly(s, room), held);
	}
	{
		Session s(Session::KeepFiles);
		s.driver->SetUniverseLock(on);
		expect(s.Status().lockBases == 2, "and is saved");
	}
	{
		// An old reference would pull the new calibration off by however far the station has moved since.
		Session s(Session::KeepFiles);
		Stations room(s);
		room.believed[0] = moved * room.believed[0];
		s.driver->SetUniverseLock(calibrating);
		SamePlace("calibrating again, a moved station (mm)", devicesOnly(s, room), jumped);
		s.driver->SetUniverseLock(calibrated);
		SamePlace("the new calibration isn't corrected by the old reference (mm)", devicesOnly(s, room), jumped);
		reportStations(s, room);
		SamePlace("nor once the stations report (mm)", devicesOnly(s, room), jumped);
		expect(s.Status().lockBases == 2, "status: both locked");
	}

	{
		Session s;
		Stations room(s);
		s.driver->SetUniverseLock(on);
		devicesOnly(s, room);
		reportStations(s, room);
		s.driver->SetUniverseLock(calibrated);
		expect(s.Status().lockBases == 2, "stations that report just before the calibration is saved count too");
	}
	{
		Session s;
		Stations room(s);
		s.driver->SetUniverseLock(on);
		devicesOnly(s, room);
		s.driver->SetUniverseLock(calibrated);
		devicesOnly(s, room);
		auto hip = [&] { return s.World(HipTracker, room.Reported(SomePose, 1)); };
		room.believed[0] = moved * room.believed[0];
		s.World(Station1, MakePose(room.believed[0]));
		fakeTicks += 11111;
		SamePlace("only one station moves and reports: its device is held (mm)", s.World(Controller, room.Reported(SomePose, 0)), held);
		SamePlace("and the silent station's device stays put (mm)", hip(), held);
		room.believed[1] = moved * room.believed[1];
		SamePlace("held as well when that station moves (mm)", hip(), held);
		s.World(Station2, MakePose(room.believed[1]));
		SamePlace("and once it reports (mm)", hip(), held);
		expect(s.Status().lockBases == 2, "status: both locked");
	}
	{
		Session s;
		Stations room(s);
		s.driver->SetUniverseLock(on);
		devicesOnly(s, room);
		s.driver->SetUniverseLock(calibrated);
		reportStations(s, room);
		s.driver->Cleanup(); // with no status request in between, which would save it too
	}
	{
		Session s(Session::KeepFiles);
		s.driver->SetUniverseLock(on);
		expect(s.Status().lockBases == 2, "a reference completed just before SteamVR closes is saved");
	}

	section("Lock Base Stations: stations that disagreed at calibration");
	{
		Session s;
		Stations room(s);
		room.believed[1].t += Vector3d(0.04, 0.0, 0.0);
		s.driver->SetUniverseLock(on);
		room.Frame(SomePose, 0);
		s.driver->SetUniverseLock(calibrated);
		room.Frame(SomePose, 0);
		Rigid previous = room.Frame(SomePose, 0);
		double largestStep = 0.0;
		for (int i = 0; i < 30; ++i)
		{
			const Rigid now = room.Frame(SomePose, 1);
			largestStep = Worse(largestStep, DistanceMm(now, previous));
			previous = now;
		}
		below("switching stations glides, largest step (mm)", largestStep, 6.0);
		SamePlace("and ends where the other station puts it (mm)", previous, SomeCalibration * Rigid{ Quaterniond::Identity(), Vector3d(0.04, 0.0, 0.0) } * SomePose);
		expect(std::fabs(s.Status().lockInconsistentM - 0.04) < 1e-6, "status: 4 cm inconsistent");
	}
}

static void TestOverrideModeTrackerNeverSeen()
{
	section("override mode: a head tracker that was never seen");
	Session s;
	Room room;
	StartAlignment(s, room, false);
	expect(s.Untouched(Headset, room.HeadsetPose(0)), "the headset's own pose, untouched");
}

static void TestOverrideMode()
{
	section("override mode: the headset follows the head tracker");
	Session s;
	Room room;
	StartAlignment(s, room, false);
	s.driver->SetSlamSync({ SlamController, true });
	Play play{ s, room };
	double worstMm = 0, worstDeg = 0, worstFilteredMm = 0;
	// The driver smooths the tracker's position, but not its rotation, with this filter and these gains.
	KalmanFilterXYZ filter;
	filter.SetQ(2.5e-7);
	filter.SetR(1.0e-5);
	filter.SetAdaptiveGain(4.0);
	auto run = [&](double seconds) {
		worstMm = worstDeg = worstFilteredMm = 0;
		for (int i = 0; i < (int)(seconds * 90); ++i)
		{
			play.Frame();
			const Rigid truth = room.Calibrated(Room::Head(play.t));
			worstMm = Worse(worstMm, DistanceMm(WorldOf(play.headOut), truth));
			worstDeg = Worse(worstDeg, AngleDeg(WorldOf(play.headOut), truth));
			Rigid tracker = room.Tracker(play.t);
			const vr::HmdVector3d_t p = filter.update(ToVr(tracker.t));
			tracker.t = Vector3d(p.v[0], p.v[1], p.v[2]);
			worstFilteredMm = Worse(worstFilteredMm, DistanceMm(WorldOf(play.headOut), room.calibration * tracker * room.mount));
		}
	};
	run(5);
	run(5);
	below("headset position error, moving (mm)", worstMm, 10.0);
	// Not exact: the tracker's rotation arrives as a float matrix, which costs up to 0.014 deg on the way to a quaternion.
	below("all of it the position filter's lag (mm)", worstFilteredMm, 0.05);
	below("headset rotation error (deg)", worstDeg, 0.1);
	below("lighthouse devices only get the calibration (mm)", DistanceMm(WorldOf(play.controllerOut), room.Calibrated(room.controller)), 1e-6);
	below("the headset's own controllers get the drift (mm)", DistanceMm(s.World(SlamController, MakePose(room.controller)), room.Calibrated(room.controller)), 5.0);

	play.still = true;
	run(2);
	run(1);
	below("headset position error, still (mm)", worstMm, 0.01);
	play.still = false;
	run(5);

	section("override mode: losing the head tracker");
	play.trackerResult = vr::TrackingResult_Running_OutOfRange;
	run(3);
	below("the headset's own tracking takes over in place (mm)", worstMm, 5.0);
	below("rotation (deg)", worstDeg, 0.2);
	protocol::SetHmdTracker strict = TrackerCommand(room, false);
	strict.slamFallback = false;
	s.driver->SetHmdTracker(strict);
	run(1);
	expect(play.headOut.poseIsValid && play.headOut.result == vr::TrackingResult_Running_OutOfRange, "no fallback: the tracker's dead-reckoned pose, reported as out of range");
	s.steamvr.rawPoses[HeadTracker].bPoseIsValid = false;
	s.Send(Headset, room.HeadsetPose(play.t), play.headOut);
	expect(!play.headOut.poseIsValid && play.headOut.deviceIsConnected, "no fallback and no tracker pose: the headset is reported as lost");
}

static void TestSmoothing()
{
	section("device smoothing");
	Session s;
	s.Filters(100);
	s.Calibrate(Controller, SomeCalibration);
	auto at = [](double x) { return MakePose({ Quaterniond::Identity(), Vector3d(x, 1, 0) }); };
	auto error = [&](double x) {
		fakeTicks += 11111;
		return DistanceMm(s.World(Controller, at(x)), SomeCalibration * Rigid{ Quaterniond::Identity(), Vector3d(x, 1, 0) });
	};
	below("the first pose isn't delayed (mm)", error(0), 1e-6);
	expect(error(0.01) > 1.0, "a 1 cm step is");
	vr::DriverPose_t lost = at(0.01), out = {};
	lost.result = vr::TrackingResult_Running_OutOfRange;
	s.Send(Controller, lost, out);
	below("losing tracking resets it (mm)", error(0.02), 1e-6);
	expect(s.Untouched(Controller + 1, at(0.3)) && s.Untouched(Controller + 1, at(0.4)), "uncalibrated devices aren't smoothed");
	s.Filters(0);
	error(0);
	below("off: a step passes straight through (mm)", error(0.01), 1e-6);
}

// A headset, head tracker and controller moving briskly enough for the driver to learn from, with lighthouse
// poses arriving late, position more so than rotation. Lighthouse reports at 250 Hz, the headset at a third of that.
struct LateLighthouse
{
	static constexpr double LagPos = 0.050, LagRot = 0.030;
	static constexpr double Ahead = 0.020; // how far the compensation expects SteamVR to extrapolate a pose

	Session& s;
	Room room;
	bool headTracker = false;
	bool deviceVelocities = false; // velocities along the device's own axes, as some drivers report them
	double t = 0.0;
	vr::DriverPose_t reported = {}, delivered = {}, trackerOut = {};
	double rmsMm = 0.0, rmsDeg = 0.0; // against where the controller is when the extrapolated pose is shown, over the last Run
	double worstTrackerMm = 0.0; // the head tracker against where lighthouse reported it, over the last Run
	bool velocityKept = true; // over the last Run
	bool allGood = true;

	static Rigid Head(double t)
	{
		// Without the quicker turns and the bobbing of a walk, the clock alignment finds no clear match.
		const Vector3d bob(0.04 * std::sin(9.7 * t), 0.02 * std::sin(11.0 * t), 0.03 * std::sin(12.3 * t));
		return { Turn(45 * std::sin(2.0 * t) + 17 * std::sin(5.1 * t), 17 * std::sin(1.7 * t)),
			Vector3d(0.25 * std::sin(1.9 * t) + 0.1 * std::sin(4.3 * t), 1.6 + 0.03 * std::sin(2.9 * t), 0.2 * std::cos(1.3 * t)) + bob };
	}
	static Rigid Hand(double t)
	{
		return { Turn(60 * std::sin(2.1 * t), 35 * std::sin(2.9 * t + 0.5), 20 * std::sin(1.7 * t)),
			Vector3d(0.3 * std::sin(3.1 * t), 1.2 + 0.2 * std::sin(2.3 * t + 1.0), -0.4 + 0.3 * std::cos(2.7 * t)) };
	}

	// What lighthouse knows of a path by now.
	template<class Path>
	static Rigid Delayed(Path path, double t) { return { path(t - LagRot).r, path(t - LagPos).t }; }
	template<class Path>
	vr::DriverPose_t Report(Path world) const
	{
		auto local = [&](double at) { return LighthouseDriver.inverse() * world(at); };
		vr::DriverPose_t p = MakePose(world(t), LighthouseDriver);
		Room::SetVelocity(p, local, t);
		if (deviceVelocities)
		{
			const Quaterniond toDevice = FromVr(p.qRotation).conjugate();
			const Vector3d v = toDevice * FromVr(p.vecVelocity), w = toDevice * FromVr(p.vecAngularVelocity);
			for (int i = 0; i < 3; ++i) { p.vecVelocity[i] = v[i]; p.vecAngularVelocity[i] = w[i]; }
		}
		return p;
	}
	vr::DriverPose_t HandPose() const { return Report([this](double at) { return room.Lighthouse(Delayed(Hand, at)); }); }
	Rigid Extrapolated(vr::DriverPose_t p) const
	{
		const Quaterniond q = FromVr(p.qRotation);
		Vector3d v = FromVr(p.vecVelocity), w = FromVr(p.vecAngularVelocity);
		if (deviceVelocities) { v = q * v; w = q * w; }
		for (int i = 0; i < 3; ++i) p.vecPosition[i] += v[i] * Ahead;
		if (w.norm() > 0) p.qRotation = ToVr(Quaterniond(Eigen::AngleAxisd(w.norm() * Ahead, w.normalized())) * q);
		return WorldOf(p);
	}
	void Step()
	{
		fakeTicks += 4000;
		t += 0.004;
		if (headTracker)
		{
			const vr::DriverPose_t tracker = Report([this](double at) { return room.calibration.inverse() * room.Calibrated(Delayed(Head, at)) * room.mount.inverse(); });
			allGood = s.Send(HeadTracker, tracker, trackerOut) && allGood;
			worstTrackerMm = Worse(worstTrackerMm, DistanceMm(WorldOf(trackerOut), Delayed(Head, t) * room.mount.inverse()));
		}
		if (std::lround(t / 0.004) % 3 == 0)
		{
			vr::DriverPose_t head = MakePose(Head(t)), out = {};
			Room::SetVelocity(head, Head, t);
			allGood = s.Send(Headset, head, out) && Identical(head, out) && allGood;
		}
		reported = HandPose();
		allGood = s.Send(Controller, reported, delivered) && allGood;
	}
	void Run(double seconds)
	{
		double mm2 = 0, deg2 = 0;
		velocityKept = true;
		worstTrackerMm = 0;
		const int n = (int)std::lround(seconds / 0.004);
		for (int i = 0; i < n; ++i)
		{
			Step();
			const Rigid shown = Extrapolated(delivered), truth = Hand(t + Ahead);
			mm2 += std::pow(DistanceMm(shown, truth), 2);
			deg2 += std::pow(AngleDeg(shown, truth), 2);
			// The drift only rescales it: SteamVR's extrapolation has to stay what the compensation assumes.
			velocityKept = velocityKept && (FromVr(delivered.vecVelocity) - FromVr(reported.vecVelocity) * room.headsetScale).norm() < 0.002
				&& FromVr(delivered.vecAngularVelocity) == FromVr(reported.vecAngularVelocity);
		}
		rmsMm = std::sqrt(mm2 / n);
		rmsDeg = std::sqrt(deg2 / n);
	}
};

static void TestLatencyWithoutTracker()
{
	const Room still = [] { Room r; r.drift = {}; return r; }();
	protocol::SetHmdTracker measured = TrackerCommand(still, true, vr::k_unTrackedDeviceIndexInvalid);
	measured.calibrationLatencyValid = true;
	measured.calibrationLatencyPos = LateLighthouse::LagPos;
	measured.calibrationLatencyRot = LateLighthouse::LagRot;

	auto uncompensated = [&](const vr::DriverPose_t& in) { // headset space
		const Rigid world = still.calibration * WorldOf(in);
		return Rigid{ world.r, Vector3d(world.t * still.headsetScale) };
	};
	// The same 10 s of motion each time, `setUp` deciding on the settings; then where the controller ends up.
	struct Result { Rigid reported, delivered; double rmsMm, rmsDeg; bool good; };
	auto play = [&](const protocol::SetHmdTracker& command, auto setUp) {
		// At the same time too: rounding depends on the clock and can move a sample across a cutoff of the predictor.
		fakeTicks = 1000000000;
		Session s;
		s.Calibrate(Controller, still.calibration);
		setUp(s);
		s.driver->SetHmdTracker(command);
		LateLighthouse late{ s, still };
		late.Run(6);
		late.Run(4);
		return Result{ uncompensated(late.reported), WorldOf(late.delivered), late.rmsMm, late.rmsDeg, late.allGood && late.velocityKept };
	};
	auto strength = [](double percent) { return [percent](Session& s) { s.Filters(0, percent); }; };
	auto lead = [](const Result& r) { return Vector3d((r.delivered.t - r.reported.t) * 1000.0); }; // mm

	section("latency compensation without a head tracker: uses the delay measured by the calibration");
	const Result off = play(measured, strength(0)), full = play(measured, strength(100));
	expect(off.good && full.good, "every pose is delivered, headset and velocities untouched");
	below("strength 0: the pose as reported (mm)", lead(off).norm(), 1e-6);
	below("strength 100: position error, share of uncompensated", full.rmsMm / off.rmsMm, 0.4);
	expect(lead(full).norm() > 5.0, "the controller is moved ahead");
	below("rotation isn't compensated: no head tracker showed its axes (deg)", AngleDeg(full.delivered, full.reported), 1e-5);

	section("latency compensation: strength");
	below("50 % applies half of it (mm)", (lead(play(measured, strength(50))) - lead(full) * 0.5).norm(), 1e-6);
	below("40 % until the overlay says otherwise (mm)", (lead(play(measured, [](Session&) { })) - lead(full) * 0.4).norm(), 1e-6);
	below("more than 100 is 100 (mm)", (lead(play(measured, strength(250))) - lead(full)).norm(), 1e-6);
	below("less than 0 is 0 (mm)", lead(play(measured, strength(-50))).norm(), 1e-6);
	below("NaN is 0 (mm)", lead(play(measured, strength(std::numeric_limits<double>::quiet_NaN()))).norm(), 1e-6);

	section("latency compensation: the measured delay");
	protocol::SetHmdTracker command = measured;
	command.calibrationLatencyValid = false;
	below("none measured: no compensation (mm)", lead(play(command, strength(100))).norm(), 1e-6);
	command = measured;
	command.calibrationLatencyPos = 0.5;
	const Result half = play(command, strength(100));
	command.calibrationLatencyPos = 0.12;
	below("longer than 120 ms is 120 ms (mm)", (lead(half) - lead(play(command, strength(100)))).norm(), 1e-6);
	expect((lead(half) - lead(full)).norm() > 1.0, "which isn't what 50 ms gives");
	command = measured;
	command.followSlamHmd = false;
	command.trackerID = HeadTracker;
	{
		// Override mode, where the calibration is all a lighthouse device gets.
		Session s;
		s.Filters(0, 100);
		s.Calibrate(Controller, still.calibration);
		s.driver->SetHmdTracker(measured);
		s.driver->SetHmdTracker(command);
		LateLighthouse late{ s, still };
		double worst = 0.0;
		for (int i = 0; i < 500; ++i)
		{
			fakeTicks += 4000;
			late.t += 0.004;
			const vr::DriverPose_t in = late.HandPose();
			worst = Worse(worst, DistanceMm(s.World(Controller, in), still.calibration * WorldOf(in)));
		}
		below("override mode doesn't compensate (mm)", worst, 1e-6);
	}

	section("latency compensation: gaps in tracking");
	{
		Session s;
		s.Filters(0, 100);
		s.Calibrate(Controller, still.calibration);
		s.driver->SetHmdTracker(measured);
		LateLighthouse late{ s, still };
		late.Run(5);
		auto shift = [&](const vr::DriverPose_t& in) { return DistanceMm(s.World(Controller, in), uncompensated(in)); };
		fakeTicks += 4000;
		late.t += 0.004;
		const double before = shift(late.HandPose());
		expect(before > 5.0, "compensated while tracked");
		vr::DriverPose_t lost = late.HandPose();
		lost.result = vr::TrackingResult_Running_OutOfRange;
		below("a pose without tracking isn't (mm)", shift(lost), 1e-6);
		fakeTicks += 4000;
		late.t += 0.004;
		below("starts over when it is back, share of before", shift(late.HandPose()) / before, 0.25);
		s.driver->SetHmdTracker(protocol::SetHmdTracker{});
		const vr::DriverPose_t in = late.HandPose();
		below("off with follow mode (mm)", DistanceMm(s.World(Controller, in), still.calibration * WorldOf(in)), 1e-6);
	}
}

static void TestLatencyWithTracker()
{
	// Tilted, as on the back of a headstrap: turning the head then shows which axes its velocities are along.
	const Rigid tilted = { Turn(80, 60, -5), Vector3d(-0.04, 0.0, 0.085) };
	struct Result { double mm, deg; };
	auto play = [](const Rigid& mount, bool deviceVelocities, double strength, auto after) {
		Session s;
		s.Filters(0, strength);
		s.Calibrate(HeadTracker, SomeCalibration);
		s.Calibrate(Controller, SomeCalibration);
		LateLighthouse late{ s };
		late.room.mount = mount;
		late.headTracker = true;
		late.deviceVelocities = deviceVelocities;
		s.driver->SetHmdTracker(TrackerCommand(late.room, true));
		late.Run(30);
		late.Run(10);
		expect(late.allGood && late.velocityKept, "every pose is delivered, headset and velocities untouched");
		const Result r{ late.rmsMm, late.rmsDeg };
		after(s, late);
		return r;
	};
	auto nothing = [](Session&, LateLighthouse&) { };

	section("latency compensation with a head tracker: learns the delay from it");
	const Result off = play(tilted, false, 0, nothing);
	const Result world = play(tilted, false, 100, [](Session& s, LateLighthouse& late) {
		const protocol::DriverStatus st = s.Status();
		below("learned rotation delay, off by (ms)", std::fabs(st.latencyMs - LateLighthouse::LagRot * 1000), 2.0);
		below("learned position delay, off by (ms)", std::fabs(st.latencyPosMs - LateLighthouse::LagPos * 1000), 2.0);
		below("the head tracker itself isn't compensated (mm)", late.worstTrackerMm, 5.0);
		expect(s.Untouched(SlamController, late.HandPose()), "nor are uncalibrated devices");

		protocol::SetHmdTracker without = TrackerCommand(late.room, true, vr::k_unTrackedDeviceIndexInvalid);
		without.calibrationLatencyValid = true;
		without.calibrationLatencyPos = LateLighthouse::LagPos;
		without.calibrationLatencyRot = LateLighthouse::LagRot;
		s.driver->SetHmdTracker(protocol::SetHmdTracker{});
		s.driver->SetHmdTracker(without);
		late.headTracker = false;
		late.Run(5);
		expect(late.allGood && late.velocityKept, "every pose is still delivered after switching to no head tracker");
		// Rotation too, unlike in a session that never had a head tracker: the axes it showed are remembered.
		const Quaterniond was = FromVr(late.reported.qRotation), is = FromVr(late.delivered.qRotation);
		expect(was.angularDistance(is) * 180.0 / EIGEN_PI > 1.0, "and rotation is still compensated");
	});
	below("position error, share of uncompensated", world.mm / off.mm, 0.3);
	below("rotation error, share of uncompensated", world.deg / off.deg, 0.3);

	section("latency compensation with a head tracker: velocities along the device's axes");
	const Result device = play(tilted, true, 100, nothing);
	below("position error, share of uncompensated", device.mm / off.mm, 0.3);
	below("rotation error, share of uncompensated", device.deg / off.deg, 0.3);

	section("latency compensation with a head tracker: worn upright");
	// Turning the head is then much the same along either axes. Undecided, only position is compensated.
	const Result upright = play(Room{}.mount, false, 100, nothing);
	below("position error, share of uncompensated", upright.mm / off.mm, 0.3);
	below("rotation error stays (deg)", std::fabs(upright.deg - off.deg), 0.05);
}

static void TestHeadFilter()
{
	// Override mode, the same motion each time. `at` runs before each frame.
	struct Frames { std::vector<vr::DriverPose_t> head; bool untouched; };
	const oneeuro::Params params = { 1.5, 0.4, 0.7 }; // not the driver's defaults
	auto filter = [](Session& s, bool enabled, const oneeuro::Params& p) {
		protocol::SetOneEuro c{};
		c.headEnabled = enabled;
		c.head = { p.minCutoff, p.beta, p.dCutoff };
		c.drift = { 3.0, 1.3, 0.6 };
		s.driver->SetOneEuro(c);
	};
	auto play = [](bool follow, int frames, auto at) {
		Session s;
		Room room;
		StartAlignment(s, room, follow);
		protocol::SetHmdTracker c = TrackerCommand(room, follow);
		c.enableAngularVelocity = true;
		s.driver->SetHmdTracker(c);
		Play p{ s, room };
		Frames out{};
		for (int i = 0; i < frames; ++i)
		{
			at(i, s, p, c);
			p.Frame();
			out.head.push_back(p.headOut);
		}
		out.untouched = p.headsetUntouched;
		return out;
	};
	// What the filter should make of the unfiltered run.
	struct Reference
	{
		oneeuro::Quat r;
		oneeuro::Vec3 t;
		bool primed = false;
		explicit Reference(const oneeuro::Params& p) { r.params = t.params = p; }
		Rigid Next(const vr::DriverPose_t& p, double dt = 0.011111)
		{
			if (!primed) dt = 1.0 / 90.0;
			primed = true;
			const vr::HmdQuaternion_t q = r.filter(p.qRotation, dt);
			const vr::HmdVector3d_t v = t.filter({ p.vecPosition[0], p.vecPosition[1], p.vecPosition[2] }, dt);
			return { FromVr(q), Vector3d(v.v[0], v.v[1], v.v[2]) };
		}
	};
	auto difference = [](const Rigid& a, const Rigid& b) { return Worse(DistanceMm(a, b), AngleDeg(a, b)); };
	const int Second = 90;

	section("head filter: override mode");
	const Frames plain = play(false, 4 * Second, [](int, Session&, Play&, protocol::SetHmdTracker&) { });
	{
		const Frames on = play(false, 4 * Second, [&](int i, Session& s, Play&, protocol::SetHmdTracker&) {
			if (i == 0) filter(s, true, params);
			if (i == 2 * Second) filter(s, false, params);
			if (i == 3 * Second) filter(s, true, params);
		});
		// The first pose, and those after a reset, have to come out as they went in.
		Reference want(params);
		double worst = 0, worstOff = 0, lag = 0;
		for (int i = 0; i < 4 * Second; ++i)
		{
			if (i == 3 * Second) want = Reference(params);
			const Rigid got = WorldOf(on.head[i]), in = WorldOf(plain.head[i]);
			if (i >= 2 * Second && i < 3 * Second) { worstOff = Worse(worstOff, difference(got, in)); continue; }
			worst = Worse(worst, difference(got, want.Next(plain.head[i])));
			lag = Worse(lag, DistanceMm(got, in));
		}
		below("filters rotation and position with the overlay's parameters (mm, deg)", worst, 1e-5);
		expect(lag > 1.0, "which does change the pose");
		below("off: passes straight through (mm, deg)", worstOff, 1e-5);
		expect(on.untouched == false, "it's the headset that moves");

		// The reported angular velocity is that of the filtered head.
		oneeuro::Vec3 turning;
		turning.params = { 8.0, 1.0, 1.0 };
		double worstTurn = 0;
		for (int i = 1; i < 2 * Second; ++i)
		{
			const vr::HmdVector3d_t w = turning.filter(quaternionAngularVelocity(on.head[i].qRotation, on.head[i - 1].qRotation, 0.011111), 0.011111);
			worstTurn = Worse(worstTurn, (FromVr(on.head[i].vecAngularVelocity) - FromVr(w.v)).norm());
		}
		below("angular velocity comes from the filtered rotation (rad/s)", worstTurn, 1e-6);
	}
	{
		// Turning the head tracker off also restarts the tracker's position filter, so this has its own unfiltered run.
		auto restart = [&](bool enabled) {
			return play(false, 2 * Second, [&, enabled](int i, Session& s, Play&, protocol::SetHmdTracker& c) {
				if (i == 0) filter(s, enabled, params);
				if (i != Second) return;
				s.driver->SetHmdTracker(protocol::SetHmdTracker{});
				s.driver->SetHmdTracker(c);
			});
		};
		const Frames off = restart(false), on = restart(true);
		below("starts over with the head tracker (mm, deg)", difference(WorldOf(on.head[Second]), WorldOf(off.head[Second])), 1e-5);
		expect(difference(WorldOf(on.head[Second - 1]), WorldOf(off.head[Second - 1])) > 1.0, "having lagged just before");
	}
	{
		const Frames on = play(false, Second, [&](int i, Session& s, Play&, protocol::SetHmdTracker&) { if (i == 0) filter(s, true, { 0.0, -1.0, 0.0 }); });
		Reference want({ 0.01, 0.0, 0.01 });
		double worst = 0;
		for (int i = 0; i < Second; ++i) worst = Worse(worst, difference(WorldOf(on.head[i]), want.Next(plain.head[i])));
		below("parameters that would freeze it are raised (mm, deg)", worst, 1e-5);
	}

	section("head filter: losing the head tracker");
	{
		auto lose = [&](bool enabled) {
			return play(false, 6 * Second, [&, enabled](int i, Session& s, Play& p, protocol::SetHmdTracker&) {
				if (i == 0) filter(s, enabled, params);
				p.trackerResult = i >= 3 * Second && i < 5 * Second ? vr::TrackingResult_Running_OutOfRange : vr::TrackingResult_Running_OK;
			});
		};
		const Frames off = lose(false), on = lose(true);
		Reference want(params);
		for (int i = 0; i < 3 * Second; ++i) want.Next(off.head[i]);
		// Not reset by the loss: it carries on from where the head was, and glides to where it is now.
		const Rigid back = WorldOf(on.head[5 * Second]), truth = WorldOf(off.head[5 * Second]);
		below("carries on from before the loss, as if 0.1 s had passed (mm, deg)", difference(back, want.Next(off.head[5 * Second], 0.1)), 1e-5);
		std::printf("     first pose back is %.1f mm and %.2f deg off\n", DistanceMm(back, truth), AngleDeg(back, truth));
	}

	section("head filter: follow mode");
	const Frames follow = play(true, 2 * Second, [&](int i, Session& s, Play&, protocol::SetHmdTracker&) { if (i == 0) filter(s, true, params); });
	expect(follow.untouched, "the headset's own pose is never filtered");
}

int main()
{
	std::setvbuf(stdout, nullptr, _IONBF, 0);
	const char* tmp = std::getenv("TEST_TMPDIR");
	fakeAppData = (tmp ? std::filesystem::path(tmp) : std::filesystem::temp_directory_path()) / "driver_pose_path_test";
	std::error_code ec;
	std::filesystem::remove_all(fakeAppData, ec); // only Bazel starts with an empty folder
	std::filesystem::create_directories(fakeAppData);
	std::filesystem::current_path(fakeAppData); // the universe probe logs to the working directory

	TestTransforms();
	TestOwners();
	TestFollowMode();
	TestFollowWithoutTracker();
	TestStayAligned();
	TestBaseStationLock();
	TestOverrideMode();
	TestOverrideModeTrackerNeverSeen();
	TestSmoothing();
	TestLatencyWithoutTracker();
	TestLatencyWithTracker();
	TestHeadFilter();

	section("test isolation");
	expect(appDataLookups > 0, "the provider's folder lookups come to the test's fake");
	std::printf("%s (%d failure%s)\n", failures ? "FAILED" : "PASSED", failures, failures == 1 ? "" : "s");
	return failures ? 1 : 0;
}
