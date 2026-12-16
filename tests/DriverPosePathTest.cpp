// SPDX-License-Identifier: AGPL-3.0-only
// Characterization tests for the driver's pose path: what ServerTrackedDeviceProvider delivers to SteamVR for
// the poses and commands it is given. They go only through its public interface (commands, DeliverDevicePose,
// GetStatus), so they should keep holding when the host is restructured (docs/architecture.md).
//
// The provider's real source is compiled into this file. Its surroundings are fakes: SteamVR, the hooks, the
// pipe, the camera engine, the clock and the local app data folder. The last one matters, as the provider
// keeps the user's base station lock file there.
//
// The clock and folder are replaced by the macros below, so they only reach code included here. If part of the
// provider moves to another .cpp, include that here too. Compiled separately it would use the real ones.

#include <windows.h>
#include <shlobj.h>

#include <chrono>
#include <filesystem>

static LONGLONG fakeTicks = 0; // microseconds
static BOOL FakeCounter(LARGE_INTEGER* out) { out->QuadPart = fakeTicks; return TRUE; }
static BOOL FakeFrequency(LARGE_INTEGER* out) { out->QuadPart = 1000000; return TRUE; }
static std::filesystem::path fakeAppData;
static int appDataLookups = 0;
static HRESULT FakeKnownFolder(REFKNOWNFOLDERID, DWORD, HANDLE, PWSTR* out)
{
	++appDataLookups;
	const std::wstring path = fakeAppData.wstring();
	*out = static_cast<PWSTR>(CoTaskMemAlloc((path.size() + 1) * sizeof(wchar_t)));
	wcscpy_s(*out, path.size() + 1, path.c_str());
	return S_OK;
}
#define QueryPerformanceCounter FakeCounter
#define QueryPerformanceFrequency FakeFrequency
#define SHGetKnownFolderPath FakeKnownFolder
#include "src/driver/ServerTrackedDeviceProvider.cpp"
#undef QueryPerformanceCounter
#undef QueryPerformanceFrequency
#undef SHGetKnownFolderPath

#include <Dense>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <map>
#include <memory>
#include <string>

// --- Fakes ---

FILE* LogFile = nullptr;
void OpenLogFile() { if (!LogFile) LogFile = std::getenv("POSE_PATH_LOG") ? stdout : std::fopen("NUL", "w"); }
void CloseLogFile() { }
tm TimeForLog() { return {}; }
void LogFlush() { std::fflush(LogFile); }

bool InjectHooks(vr::IVRDriverContext*) { return true; }
bool EnsurePoseHooks(vr::IVRDriverContext*) { return true; }
void DisableHooks() { }

IPCServer::~IPCServer() { }
void IPCServer::Run() { }
void IPCServer::Stop() { }

// The camera engine and everything that decides who owns the poses.
namespace qlhs
{
	static alignment::Owner owner;
	static bool profilePending, forwards;
	static alignment::Method method;
	static int poseCalls;
	static void Reset()
	{
		owner = alignment::Owner::SpaceSync;
		profilePending = false;
		forwards = true;
		method = alignment::Method::Automatic;
		poseCalls = 0;
	}

	void Init(vr::IVRDriverContext*) { }
	void Cleanup() { }
	void RunFrame() { }
	void SetMethod(alignment::Method m) { method = m; }
	void SetProfilePending(bool p) { profilePending = p; }
	void HeadsetObserved(const std::string&, bool) { }
	bool RestartRequired() { return false; }
	InitReason Reason() { return InitReason::Running; }
	alignment::Owner CurrentOwner() { return alignment::GateProfile(owner, profilePending); }
	alignment::Yield CurrentYield() { return owner == alignment::Owner::External ? alignment::Yield::StandaloneQuestLHSync : alignment::Yield::None; }
	// When cameras own the poses, moves everything up 10 m, which nothing else here does.
	PoseResult Pose(uint32_t, vr::DriverPose_t& pose)
	{
		++poseCalls;
		const bool camera = CurrentOwner() == alignment::Owner::Camera;
		if (camera) pose.vecWorldFromDriverTranslation[1] += 10.0;
		return { CurrentOwner(), camera, forwards };
	}
}

struct FakeSteamVR : vr::IVRDriverContext, vr::IVRProperties, vr::IVRServerDriverHost
{
	std::string serial = "HEADSET-A";
	struct Lighthouse { std::string serial; vr::ETrackedDeviceClass deviceClass; };
	std::map<uint32_t, Lighthouse> lighthouse; // by device index; others belong to another tracking system
	vr::TrackedDevicePose_t rawPoses[vr::k_unMaxTrackedDeviceCount] = {}; // what override mode reads the tracker from

	void* GetGenericInterface(const char* version, vr::EVRInitError* error) override
	{
		if (error) *error = vr::VRInitError_None;
		const std::string v = version;
		if (v == vr::IVRProperties_Version) return static_cast<vr::IVRProperties*>(this);
		if (v == vr::IVRServerDriverHost_Version) return static_cast<vr::IVRServerDriverHost*>(this);
		static char unused[8]; // interfaces that must exist but are never called
		return unused;
	}
	vr::DriverHandle_t GetDriverHandle() override { return 1; }

	vr::ETrackedPropertyError ReadPropertyBatch(vr::PropertyContainerHandle_t container, vr::PropertyRead_t* batch, uint32_t count) override
	{
		const auto device = lighthouse.find((uint32_t)container - 1);
		const bool isLighthouse = device != lighthouse.end();
		for (uint32_t i = 0; i < count; ++i)
		{
			auto& p = batch[i];
			std::string text;
			if (p.prop == vr::Prop_DeviceClass_Int32 && isLighthouse && p.unBufferSize >= sizeof(int32_t))
			{
				const int32_t value = device->second.deviceClass;
				std::memcpy(p.pvBuffer, &value, sizeof value);
				p.unTag = vr::k_unInt32PropertyTag;
				p.unRequiredBufferSize = sizeof value;
				p.eError = vr::TrackedProp_Success;
				continue;
			}
			if (p.prop == vr::Prop_SerialNumber_String) text = isLighthouse ? device->second.serial : serial;
			else if (p.prop == vr::Prop_ModelNumber_String) text = "Model";
			else if (p.prop == vr::Prop_TrackingSystemName_String) text = isLighthouse ? "lighthouse" : "system";
			else { p.eError = vr::TrackedProp_UnknownProperty; p.unRequiredBufferSize = 0; continue; }
			p.unTag = vr::k_unStringPropertyTag;
			p.unRequiredBufferSize = (uint32_t)text.size() + 1;
			p.eError = p.unBufferSize >= p.unRequiredBufferSize ? vr::TrackedProp_Success : vr::TrackedProp_BufferTooSmall;
			if (p.eError == vr::TrackedProp_Success) std::memcpy(p.pvBuffer, text.c_str(), p.unRequiredBufferSize);
		}
		return vr::TrackedProp_Success;
	}
	vr::ETrackedPropertyError WritePropertyBatch(vr::PropertyContainerHandle_t, vr::PropertyWrite_t*, uint32_t) override { return vr::TrackedProp_Success; }
	const char* GetPropErrorNameFromEnum(vr::ETrackedPropertyError) override { return ""; }
	vr::PropertyContainerHandle_t TrackedDeviceToPropertyContainer(vr::TrackedDeviceIndex_t id) override { return id + 1; }

	void GetRawTrackedDevicePoses(float, vr::TrackedDevicePose_t* out, uint32_t count) override { std::memcpy(out, rawPoses, count * sizeof *out); }
	bool TrackedDeviceAdded(const char*, vr::ETrackedDeviceClass, vr::ITrackedDeviceServerDriver*) override { return false; }
	void TrackedDevicePoseUpdated(uint32_t, const vr::DriverPose_t&, uint32_t) override { }
	void VsyncEvent(double) override { }
	void VendorSpecificEvent(uint32_t, vr::EVREventType, const vr::VREvent_Data_t&, double) override { }
	bool IsExiting() override { return false; }
	bool PollNextEvent(vr::VREvent_t*, uint32_t) override { return false; }
	void RequestRestart(const char*, const char*, const char*, const char*) override { }
	uint32_t GetFrameTimings(vr::Compositor_FrameTiming*, uint32_t) override { return 0; }
	void SetDisplayEyeToHead(uint32_t, const vr::HmdMatrix34_t&, const vr::HmdMatrix34_t&) override { }
	void SetDisplayProjectionRaw(uint32_t, const vr::HmdRect2_t&, const vr::HmdRect2_t&) override { }
	void SetRecommendedRenderTargetSize(uint32_t, uint32_t, uint32_t) override { }
};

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
	std::unique_ptr<ServerTrackedDeviceProvider> driver;

	enum Files { Fresh, KeepFiles }; // KeepFiles: what the previous session saved is still there
	explicit Session(Files files = Fresh)
	{
		std::error_code ec;
		if (files == Fresh) std::filesystem::remove_all(fakeAppData / BRAND_APPDATA_DIR, ec);
		qlhs::Reset();
		fakeTicks += 1000000;
		vr::CleanupDriverContext(); // forget the previous session's SteamVR
		driver = std::make_unique<ServerTrackedDeviceProvider>();
		if (driver->Init(&steamvr) != vr::VRInitError_None)
		{
			std::printf("FAIL driver did not initialise\n");
			std::exit(1);
		}
	}

	// What SteamVR receives for this pose; false if nothing.
	bool Send(uint32_t id, const vr::DriverPose_t& in, vr::DriverPose_t& out)
	{
		int delivered = 0;
		driver->DeliverDevicePose(id, in, [&](const vr::DriverPose_t& p) { out = p; ++delivered; });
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
	// No latency compensation, so a device's position doesn't depend on a learned predictor.
	void Filters(double smoothing)
	{
		protocol::SetOneEuro c{};
		c.head = { 5.0, 0.8, 1.0 };
		c.drift = { 3.0, 1.3, 0.6 };
		c.deviceSmoothing = smoothing;
		c.latencyCompensation = 0.0;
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
		qlhs::forwards = false;
		expect(!s.Send(Controller, in, out), "a pose the camera engine withholds isn't delivered");
		qlhs::forwards = true;
		qlhs::owner = Owner::SpaceSync;
		expect(s.Untouched(Controller, in), "handing back clears the calibration until the overlay sends it again");
		s.Calibrate(Controller, SomeCalibration);
		below("which then applies (mm)", DistanceMm(s.World(Controller, in), SomeCalibration * SomePose), 1e-6);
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

	section("follow mode doesn't outlive a hand-over");
	{
		Session s;
		Room room;
		StartAlignment(s, room, true);
		Play play{ s, room };
		play.Run(3);
		expect(s.Status().driftValid, "aligned before");
		qlhs::owner = Owner::Camera;
		play.Frame();
		qlhs::owner = Owner::SpaceSync;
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
		expect(s.Untouched(Controller, in), "calibration dropped");
		s.Calibrate(Controller, SomeCalibration);
		expect(s.Untouched(Controller, in), "still off if only the calibration is sent");
		protocol::AlignmentPolicy policy{};
		strcpy_s(policy.serial, "HEADSET-A");
		policy.method = protocol::AlignmentMethod::SpaceSync;
		s.driver->SetAlignmentPolicy(policy);
		expect(s.Untouched(Controller, in) && qlhs::method == alignment::Method::Automatic, "a policy for the old headset is ignored");
		strcpy_s(policy.serial, "HEADSET-B");
		s.driver->SetAlignmentPolicy(policy);
		expect(qlhs::method == alignment::Method::SpaceSync, "a policy for the new headset is accepted");
		s.World(Controller, in);
		s.Calibrate(Controller, SomeCalibration);
		below("and its calibration applies (mm)", DistanceMm(s.World(Controller, in), SomeCalibration * SomePose), 1e-6);

		// The overlay can be faster than the next pose. The owner then never changes, only the headset does.
		s.steamvr.serial = "HEADSET-C";
		strcpy_s(policy.serial, "HEADSET-C");
		s.driver->SetAlignmentPolicy(policy);
		expect(s.Untouched(Controller, in), "dropped too if the new policy arrives before the first pose");
	}

	section("after shutdown poses pass through untouched");
	{
		Session s;
		s.Calibrate(Controller, SomeCalibration);
		s.World(Controller, in);
		s.driver->Cleanup();
		expect(s.Untouched(Controller, in), "calibrated device");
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
		qlhs::owner = alignment::Owner::SpaceSync;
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

	section("test isolation");
	expect(appDataLookups > 0, "the provider's folder lookups come to the test's fake");
	std::printf("%s (%d failure%s)\n", failures ? "FAILED" : "PASSED", failures, failures == 1 ? "" : "s");
	return failures ? 1 : 0;
}
