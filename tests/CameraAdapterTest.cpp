// SPDX-License-Identifier: AGPL-3.0-only
// How cameras share the poses with Lighthouse calibration: the real host, ownership decision (AlignmentArbiter.cpp),
// Lighthouse engine and camera adapter (QuestLHSyncEmbedded.cpp), over a fake QuestLHSync. DriverPosePathTest fakes
// the decision and the adapter, so what decides the owner is covered only here.
//
// Another driver takes over by loading a DLL with its name, at an exact point of a pose, on the same thread.

#define REAL_CAMERA_ADAPTER
#include "tests/FakeDriverHost.h"

#include <chrono>
#include <fstream>
#include <future>
#include <memory>
#include <new>
#include <vector>

IPCServer::~IPCServer() { }
void IPCServer::Run() { }
void IPCServer::Stop() { }

using alignment::Method;
using alignment::Owner;
using alignment::Reason;
using alignment::State;
using Camera = alignment::CameraAvailability;

// --- Checks ---

static int failures = 0;
static void section(const char* name) { std::printf("\n== %s\n", name); }
static void expect(bool ok, const char* what)
{
	std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
	if (!ok) ++failures;
}

// --- The fake QuestLHSync ---

static const uint32_t Headset = 0, Controller = 5, Station = 10;

struct FakeEngine
{
	std::recursive_mutex mutex;
	bool started = false, stopped = false;
	bool isLHSync = false;                                        // which of the two engines was started
	int frames = 0;
	bool connecting = false, hiding = false, holding = false;     // what it claims the headset with
	bool off = false, steady = true, gravitySetting = true;       // off: wired headset or shutdown
	bool looked = false; std::string bound;                       // the headset it classified
	Camera headset = Camera::Available;                           // and what it made of it
	std::atomic<bool> gravity{ false }, relations{ false };       // effects, as they are now
	int passes = 0;
	int stations = 0;                                             // poses it got only to keep a base station's place
	vr::DriverPose_t raw = {};                                    // the last pose it was given
	bool lockedInPass = true;
	std::function<void()> duringPass;                             // once the pose is worked out, before the owner is checked
	std::function<void()> afterOwnerCheck;                        // the pass goes on to update the effects, then writes the pose
};
static std::unique_ptr<FakeEngine> engine;
static bool engineFails = false; // LHSync can't start

static bool LockIsHeld(std::recursive_mutex& mutex)
{
	return std::async(std::launch::async, [&] {
		if (!mutex.try_lock()) return true;
		mutex.unlock();
		return false;
	}).get();
}

namespace qlhs
{
	void EngineInit(vr::IVRDriverContext*) { engine->started = true; }
	void EngineCleanup()
	{
		{ std::lock_guard<std::recursive_mutex> l(engine->mutex); engine->off = true; EngineEnabled(false); }
		engine->stopped = true;
	}
	void EngineRunFrame() { ++engine->frames; }
	CameraState EngineState()
	{
		std::lock_guard<std::recursive_mutex> l(engine->mutex);
		return { true, engine->connecting, engine->hiding, engine->holding && !engine->off, engine->headset };
	}
	std::recursive_mutex& EngineMutex() { return engine->mutex; }
	// Like QuestLHSync's: the headset's own pose only feeds the solver. Lighthouse devices are aligned (here: moved up
	// 10 m, which nothing else does), or else hidden, except base stations.
	bool EngineApply(uint32_t id, vr::DriverPose_t& pose)
	{
		++engine->passes;
		engine->raw = pose;
		engine->lockedInPass = engine->lockedInPass && LockIsHeld(engine->mutex);
		bool changed = false;
		if (id != Headset && engine->holding) { pose.vecWorldFromDriverTranslation[1] += 10.0; changed = true; }
		else if (id != Headset && id != Station && engine->hiding)
		{
			pose.poseIsValid = false;
			pose.result = vr::TrackingResult_Running_OutOfRange;
			changed = true;
		}
		if (auto hook = std::exchange(engine->duringPass, nullptr)) hook();
		return changed;
	}
	EffectSettings EngineEffectSettings()
	{
		if (auto hook = std::exchange(engine->afterOwnerCheck, nullptr)) hook();
		return { engine->off, engine->steady, engine->gravitySetting };
	}
	void EngineSetEffects(bool gravity, bool relations) noexcept { engine->gravity = gravity; engine->relations = relations; }
	void EngineStopEffects() noexcept { EngineSetEffects(false, false); }
	bool EngineBoundHeadset(std::string& serial) { serial = engine->bound; return engine->looked; }
	const CameraEngine& LHSyncEngine()
	{
		static const CameraEngine lhsync{ "LHSync", [](vr::IVRDriverContext* c) { EngineInit(c); ::engine->isLHSync = true; return !engineFails; }, EngineCleanup,
			EngineRunFrame, EngineState, EngineMutex, EngineApply, EngineEffectSettings, EngineSetEffects, EngineBoundHeadset,
			[](uint32_t, const vr::DriverPose_t&) { ++::engine->stations; ::engine->lockedInPass = ::engine->lockedInPass && LockIsHeld(::engine->mutex); } };
		return lhsync;
	}

	static void Reset()
	{
		reason = InitReason::Stopped;
		started = restartRequired = false;
		activeEngine = &questLHSync;
	}
}
namespace alignment
{
	// A freshly loaded arbiter and adapter. Their state is global, as there is one of each per vrserver.
	static void Reset()
	{
		method = Method::Automatic;
		profilePending = upstreamLoaded = upstreamLogged = standaloneLogged = false;
		externalFence.~ExternalLoadFence();
		new (&externalFence) qlhs::ExternalLoadFence;
		qlhs::Reset();
	}
}

// --- Other drivers. The fixture DLL refuses to load unless the fence was stopped before its DllMain. ---

static bool beforeOurs = false; // loaded before our driver, so before anything watches for it
extern "C" __declspec(dllexport) BOOL TestNotificationHasRun() { return beforeOurs || qlhs::externalFence.Stopped(); }

struct OtherDriver { const char* name; std::string dll; Reason reason; };
static OtherDriver otherDrivers[] = {
	{ "standalone QuestLHSync", "", Reason::StandaloneQuestLHSync },
	{ "standalone LHSync", "", Reason::StandaloneQuestLHSync },
	{ "upstream SpaceSync", "", Reason::UpstreamSpaceSync },
};
static std::vector<HMODULE> loaded;
static void Load(const OtherDriver& other)
{
	const HMODULE dll = LoadLibraryA(other.dll.c_str()); // found beside the test, as on Windows Bazel makes no runfiles folder
	if (dll) { loaded.push_back(dll); return; }
	std::printf("     %s: error %lu\n", other.dll.c_str(), GetLastError());
	expect(false, "the other driver's DLL loads, after the fence was stopped");
}
static void Unload() { for (HMODULE dll : loaded) FreeLibrary(dll); loaded.clear(); }

// --- A SteamVR session ---

static vr::DriverPose_t MakePose()
{
	vr::DriverPose_t p = {};
	p.qWorldFromDriverRotation = p.qDriverFromHeadRotation = p.qRotation = { 1, 0, 0, 0 };
	p.vecPosition[0] = 0.5; p.vecPosition[1] = 1.0; p.vecPosition[2] = -0.25;
	p.result = vr::TrackingResult_Running_OK;
	p.poseIsValid = p.deviceIsConnected = true;
	return p;
}
static const vr::DriverPose_t In = MakePose();

static std::string engineSetting; // driver_spaceswitch.cameraEngine of the sessions

// One at a time: the arbiter's and the adapter's state is global.
struct Session
{
	FakeSteamVR steamvr;
	std::unique_ptr<DriverHost> driver;

	// already: another driver that SteamVR loaded before ours.
	explicit Session(bool cameras = true, const OtherDriver* already = nullptr)
	{
		engine = std::make_unique<FakeEngine>();
		engine->looked = true;
		engine->bound = steamvr.serial;
		alignment::Reset();
		steamvr.settings.cameras = cameras;
		steamvr.settings.cameraEngine = engineSetting;
		if (already) { beforeOurs = true; Load(*already); beforeOurs = false; }
		fakeTicks += 1000000;
		vr::CleanupDriverContext();
		driver = std::make_unique<DriverHost>();
		if (driver->Init(&steamvr) != vr::VRInitError_None)
		{
			std::printf("FAIL driver did not initialise\n");
			std::exit(1);
		}
		if (dllWatches != (engine->started ? 1 : 0)) expect(false, "one watch for other drivers per started engine");
	}
	~Session()
	{
		onDriverLookup = nullptr;
		driver.reset();
		if (!StopWatchingDllLoads()) expect(false, "the session's DLL watch ends");
		Unload();
	}

	// Whatever happens to a pose, SteamVR gets it exactly once.
	vr::DriverPose_t Send(uint32_t id)
	{
		int delivered = 0;
		vr::DriverPose_t out = {};
		fakeTicks += 11111;
		driver->DeliverDevicePose(id, In, [&](const vr::DriverPose_t& p) { out = p; ++delivered; });
		if (delivered != 1) expect(false, "every pose is delivered exactly once");
		return out;
	}
	// The overlay's calibration: 1 m sideways, so it can't be mistaken for the cameras' alignment.
	void Calibrate()
	{
		const vr::HmdVector3d_t t = { 1.0, 0.0, 0.0 };
		const vr::HmdQuaternion_t r = { 1, 0, 0, 0 };
		driver->SetDeviceTransform(protocol::SetDeviceTransform(Controller, true, t, r, 1.0));
	}
	void Policy(alignment::Method method, const char* serial)
	{
		protocol::AlignmentPolicy policy{};
		policy.method = method;
		strcpy_s(policy.serial, serial);
		driver->SetAlignmentPolicy(policy);
	}
	protocol::DriverStatus Status() { protocol::DriverStatus s{}; driver->GetStatus(s); return s; }
	bool Is(State state, Reason reason, Camera cameras)
	{
		const auto s = Status();
		return s.state == state && s.reason == reason && s.cameras == cameras;
	}
	bool Is(State state) { return Status().state == state; }
};

static bool Pose(const vr::DriverPose_t& p, double x, double y, bool valid = true)
{
	return p.vecWorldFromDriverTranslation[0] == x && p.vecWorldFromDriverTranslation[1] == y && p.vecWorldFromDriverTranslation[2] == 0 &&
		std::equal(p.vecPosition, p.vecPosition + 3, In.vecPosition) && p.qWorldFromDriverRotation.w == 1 && p.qRotation.w == 1 &&
		p.poseIsValid == valid && p.deviceIsConnected && (p.result == vr::TrackingResult_Running_OK) == valid;
}
static bool Untouched(const vr::DriverPose_t& p) { return Pose(p, 0, 0); }
static bool ByLighthouse(const vr::DriverPose_t& p) { return Pose(p, 1, 0); }
static bool ByCameras(const vr::DriverPose_t& p) { return Pose(p, 0, 10); }
static bool Hidden(const vr::DriverPose_t& p) { return Pose(p, 0, 0, false); }

// Sends a pose and checks how often the camera engine processed it.
static bool Passes(Session& s, uint32_t id, int passes, bool (*as)(const vr::DriverPose_t&))
{
	const int before = engine->passes;
	const auto out = s.Send(id);
	return as(out) && engine->passes - before == passes;
}

// --- Tests ---

static void TestOnePass()
{
	section("one camera pass per pose, whoever owns the poses");
	{
		Session s;
		s.Calibrate();
		expect(Passes(s, Controller, 1, ByLighthouse), "cameras idle: Lighthouse aligns, cameras see the pose once");
		expect(Untouched(engine->raw), "and see it raw, without the calibration");
		expect(!engine->relations && engine->gravity, "base-station averaging off, gravity estimation on");
		engine->holding = true;
		expect(Passes(s, Controller, 1, ByCameras), "cameras aligned: only their alignment is applied");
		expect(Passes(s, Headset, 1, Untouched), "the headset's own pose feeds them, unchanged");
		expect(Passes(s, Station, 1, ByCameras), "base stations are aligned too");
		expect(engine->relations && engine->gravity, "base-station averaging and gravity estimation on");
		expect(engine->lockedInPass, "each pass holds the engine's lock");
	}

	section("hiding a device");
	{
		Session h;
		engine->hiding = true;
		expect(Passes(h, Controller, 1, Hidden), "controller: delivered as invalid, not dropped");
		expect(Passes(h, Station, 1, Untouched), "base station: still shown");
		h.Policy(alignment::Method::Lighthouse, "HEADSET-A");
		expect(Passes(h, Controller, 1, Untouched), "not hidden if Lighthouse calibration is selected");
	}
}

static void TestNoPass()
{
	section("poses the cameras must not see");
	{
		Session s(false);
		s.Calibrate();
		expect(!engine->started && s.Is(State::Lighthouse, Reason::None, Camera::Disabled), "switched off in SteamVR's settings: not started");
		s.Send(Controller); s.Calibrate();
		expect(Passes(s, Controller, 0, ByLighthouse), "Lighthouse aligns alone");
		s.Policy(alignment::Method::Cameras, "HEADSET-A");
		expect(Passes(s, Controller, 0, Untouched) && s.Is(State::Unavailable, Reason::CamerasUnavailable, Camera::Disabled), "with Cameras selected, nobody does, and status says why");
	}
	{
		Session s;
		engine->holding = true;
		s.Send(Controller);
		engine->looked = false; // so that only the pending profile keeps them out, not the restart latch
		s.steamvr.serial = "HEADSET-B";
		expect(Passes(s, Controller, 0, Untouched) && s.Is(State::Waiting, Reason::ProfilePending, Camera::Available), "a new headset's profile is pending: nobody aligns");
		const int before = engine->stations;
		expect(Passes(s, Station, 0, Untouched) && engine->stations - before == (engine->isLHSync ? 1 : 0) && engine->lockedInPass,
			"LHSync still learns where a base station is");
		s.Policy(alignment::Method::Automatic, "HEADSET-B");
		expect(Passes(s, Controller, 1, ByCameras), "they carry on once it arrives");
	}
	{
		Session s;
		engine->holding = true;
		s.Send(Controller);
		s.driver->Cleanup();
		expect(engine->stopped && !engine->relations && !engine->gravity, "shutdown: engine stopped, effects off");
		expect(Passes(s, Controller, 0, Untouched), "poses pass through");
	}
}

static void TestTakeover()
{
	for (const auto& other : otherDrivers)
	{
		section((std::string("another driver loads: ") + other.name).c_str());
		{
			Session s;
			engine->holding = true;
			expect(Passes(s, Controller, 1, ByCameras) && engine->relations, "cameras align before");
			bool effectsOffAtOnce = false;
			engine->duringPass = [&] { Load(other); effectsOffAtOnce = !engine->relations && !engine->gravity; };
			expect(Passes(s, Controller, 1, Untouched), "during the pass: the camera result is discarded");
			expect(effectsOffAtOnce, "effects stop while the DLL is loading");
			expect(s.Is(State::StandingBy, other.reason, Camera::OtherDriverLoaded), "status names the other driver");
			expect(Passes(s, Controller, 0, Untouched) && Passes(s, Headset, 0, Untouched), "later poses are left alone, unseen by the cameras");
			qlhs::EngineEnabled(true);
			expect(!engine->relations && !engine->gravity, "the worker can't turn effects back on");
			Unload();
			expect(Passes(s, Controller, 0, Untouched) && s.Is(State::StandingBy), "still so after that DLL is unloaded");
		}
		{
			Session s;
			engine->holding = true;
			s.Send(Controller);
			engine->afterOwnerCheck = [&] { Load(other); };
			expect(Passes(s, Controller, 1, Untouched), "after cameras were found to own the pose: still discarded, by the fence");
			expect(!engine->relations && !engine->gravity && s.Is(State::StandingBy), "effects are off, status says external");
		}
		{
			Session s;
			engine->holding = true;
			s.Send(Controller);
			vr::DriverPose_t out = {};
			s.driver->DeliverDevicePose(Controller, In, [&](const vr::DriverPose_t& p) { Load(other); out = p; });
			expect(ByCameras(out), "while SteamVR is given the pose: that pose keeps the camera alignment");
			expect(!engine->relations && !engine->gravity, "effects are off");
			expect(Passes(s, Controller, 0, Untouched) && s.Is(State::StandingBy), "the next pose is left alone");
		}
		{
			// The adapter is called directly here, to see which owner it reports for the pose.
			Session s;
			engine->holding = true;
			s.Send(Controller);
			vr::DriverPose_t pose = In;
			int before = 0, after = 0;
			onDriverLookup = [&] { ++(ByCameras(pose) ? after : before); };
			const Owner owner = qlhs::Pose(Controller, pose);
			onDriverLookup = nullptr;
			expect(ByCameras(pose) && owner == Owner::Camera, "a pose the cameras wrote is reported as theirs");
			// So that a driver loading after the write can't change whose pose it was.
			expect(before > 0 && after == 0, "once it is written, nothing asks about other drivers again");
			Load(other);
			expect(!engine->relations && !engine->gravity, "one that loads now: effects are off");
			expect(Passes(s, Controller, 0, Untouched) && s.Is(State::StandingBy), "the next pose is left alone");
		}
		{
			Session s;
			s.Calibrate();
			s.Send(Controller); s.Calibrate();
			expect(Passes(s, Controller, 1, ByLighthouse), "Lighthouse aligns before");
			Load(other);
			expect(Passes(s, Controller, 0, Untouched), "between poses: Lighthouse yields too");
			s.Calibrate();
			expect(Passes(s, Controller, 0, Untouched), "and a calibration sent afterwards isn't applied");
		}
		{
			Session s(true, &other);
			expect(!engine->started, "loaded before our driver: the camera engine isn't started");
			expect(s.Is(State::StandingBy, other.reason, Camera::OtherDriverLoaded), "status names the other driver");
			s.Calibrate();
			expect(Passes(s, Controller, 0, Untouched) && Passes(s, Headset, 0, Untouched), "every pose is left alone");
			Unload();
			expect(Passes(s, Controller, 0, Untouched) && s.Status().reason == other.reason, "still so after that DLL is unloaded");
		}
	}
}

static void TestBothOtherDrivers()
{
	// Whichever came first, status names upstream SpaceSync.
	const auto& standalone = otherDrivers[0];
	const auto& upstream = otherDrivers[2];
	section("both other drivers load: standalone QuestLHSync, then upstream SpaceSync");
	{
		Session s;
		engine->holding = true;
		s.Send(Controller);
		Load(standalone);
		s.Send(Controller);
		Load(upstream);
		expect(s.Status().reason == upstream.reason, "upstream SpaceSync is named");
		expect(Passes(s, Controller, 0, Untouched) && s.Is(State::StandingBy), "poses are left alone");
	}
	section("both other drivers load: upstream SpaceSync, then standalone QuestLHSync");
	{
		Session s;
		engine->holding = true;
		s.Send(Controller);
		Load(upstream);
		s.Send(Controller);
		Load(standalone);
		expect(s.Status().reason == upstream.reason, "upstream SpaceSync is still named");
		expect(Passes(s, Controller, 0, Untouched) && s.Is(State::StandingBy), "poses are left alone");
	}
}

static void TestHandOff()
{
	section("Automatic: from Lighthouse to cameras and back");
	{
		Session s;
		s.Calibrate();
		s.Send(Controller); s.Calibrate();
		expect(Passes(s, Controller, 1, ByLighthouse) && s.Is(State::Lighthouse), "Lighthouse aligns");
		engine->connecting = true;
		expect(Passes(s, Controller, 1, Untouched) && s.Is(State::Cameras), "cameras connecting: they own the poses, unaligned so far");
		engine->holding = true;
		expect(Passes(s, Controller, 1, ByCameras), "cameras aligned");
		engine->connecting = false;
		expect(Passes(s, Controller, 1, ByCameras) && s.Is(State::Cameras), "link lost: they keep their alignment");
		engine->holding = false;
		expect(Passes(s, Controller, 1, Untouched) && s.Is(State::Lighthouse), "alignment lost: back to Lighthouse, its old calibration dropped");
		expect(!engine->relations && engine->gravity, "base-station averaging off again");
		s.Calibrate();
		expect(Passes(s, Controller, 1, ByLighthouse), "it aligns once the overlay sends it again");
	}

	section("the method is changed while cameras hold an alignment");
	{
		Session s;
		engine->holding = true;
		expect(Passes(s, Controller, 1, ByCameras), "Automatic: cameras");
		s.Policy(alignment::Method::Lighthouse, "HEADSET-A");
		expect(Passes(s, Controller, 1, Untouched) && s.Is(State::Lighthouse), "Lighthouse calibration: the camera alignment is no longer applied");
		expect(!engine->relations, "nor their base-station averaging");
		s.Calibrate();
		expect(Passes(s, Controller, 1, ByLighthouse), "Lighthouse aligns");
		s.Policy(alignment::Method::Cameras, "HEADSET-A");
		expect(Passes(s, Controller, 1, ByCameras) && engine->relations, "Cameras: they take over again");
	}

	section("Cameras selected, with nothing to align by");
	{
		Session s;
		s.Policy(alignment::Method::Cameras, "HEADSET-A");
		s.Calibrate();
		expect(Passes(s, Controller, 1, Untouched) && s.Is(State::Waiting, Reason::HeadsetModule, Camera::Available), "nobody aligns: no fallback to Lighthouse");
	}
}

static void TestHeadsetsCamerasCannotUse()
{
	for (const auto headset : { Camera::WiredHeadset, Camera::UnsupportedHeadset })
	{
		section(headset == Camera::WiredHeadset ? "a wired headset" : "a headset the cameras don't support");
		Session s;
		engine->headset = headset;
		expect(s.Is(State::Lighthouse, Reason::None, headset), "Automatic: Lighthouse, as before");
		s.Policy(alignment::Method::Cameras, "HEADSET-A");
		expect(s.Is(State::Unavailable, Reason::CamerasUnavailable, headset), "Cameras: unavailable, rather than waiting for ever");
		expect(Passes(s, Controller, 1, Untouched), "and nobody aligns");
	}

	section("an unsupported headset is replaced");
	{
		Session s;
		engine->headset = Camera::UnsupportedHeadset;
		s.Policy(alignment::Method::Cameras, "HEADSET-A");
		s.steamvr.serial = "HEADSET-B";
		s.Policy(alignment::Method::Cameras, "HEADSET-B");
		expect(s.Is(State::Unavailable, Reason::CamerasUnavailable, Camera::RestartRequired), "restart needed: the engine's verdict was on the old one");
	}
}

// Runs steps with the driver's log in a file, and returns the lines about the method and the owner.
static std::vector<std::string> HandOffLog(const std::function<void()>& steps)
{
	const auto path = fakeAppData / "handoff.log";
	FILE* const before = LogFile;
	LogFile = std::fopen(path.string().c_str(), "w");
	if (!LogFile) { std::printf("FAIL can't write %s\n", path.string().c_str()); std::exit(1); }
	steps();
	std::fclose(LogFile);
	LogFile = before;
	std::vector<std::string> lines;
	std::ifstream in(path);
	for (std::string line; std::getline(in, line);)
	{
		line.erase(0, std::strlen("[00:00:00] "));
		if (line.rfind("Alignment method: ", 0) == 0 || line.rfind("Pose owner: ", 0) == 0) lines.push_back(line);
	}
	return lines;
}
static void ExpectLog(const char* what, const std::vector<std::string>& got, const std::vector<std::string>& want)
{
	expect(got == want, what);
	if (got != want) for (const auto& line : got) std::printf("     got: %s\n", line.c_str());
}

static void TestLog()
{
	section("the log tells every hand-off, once, and why");
	ExpectLog("methods and cameras", HandOffLog([] {
		Session s;
		for (int i = 0; i < 3; ++i) { s.Policy(Method::Automatic, "HEADSET-A"); s.Send(Controller); s.Status(); }
		engine->connecting = true; s.Send(Controller); s.Send(Controller);
		engine->hiding = true; s.Send(Controller);
		engine->hiding = false; engine->holding = true; s.Send(Controller);
		s.Policy(Method::Lighthouse, "HEADSET-A"); s.Send(Controller); s.Send(Controller);
		s.Policy(Method::Cameras, "HEADSET-A"); s.Send(Controller);
		engine->connecting = engine->holding = false; s.Send(Controller);
	}), {
		"Alignment method: Automatic",
		"Pose owner: Lighthouse calibration (cameras not connected)",
		"Pose owner: Lighthouse calibration -> cameras (cameras connecting)",
		"Alignment method: Lighthouse calibration",
		"Pose owner: cameras -> Lighthouse calibration (selected)",
		"Alignment method: Cameras",
		"Pose owner: Lighthouse calibration -> cameras (cameras have an alignment)",
		"Pose owner: cameras -> nobody (cameras not connected)",
	});
	ExpectLog("another headset", HandOffLog([] {
		Session s;
		engine->holding = true;
		s.Send(Controller);
		s.steamvr.serial = "HEADSET-B";
		s.Send(Controller);
		s.Policy(Method::Automatic, "HEADSET-B"); s.Send(Controller);
	}), {
		"Pose owner: cameras (cameras have an alignment)",
		"Pose owner: cameras -> nobody (waiting for this headset's profile)",
		"Alignment method: Automatic",
		"Pose owner: nobody -> Lighthouse calibration (cameras unavailable until SteamVR restarts: the headset changed)",
	});
	for (const auto& [headset, why] : { std::pair{ Camera::WiredHeadset, "wired headset" }, std::pair{ Camera::UnsupportedHeadset, "unsupported headset" } })
		ExpectLog(why, HandOffLog([headset = headset] {
			Session s;
			engine->headset = headset;
			s.Policy(Method::Cameras, "HEADSET-A"); s.Send(Controller);
		}), {
			"Alignment method: Cameras",
			std::string("Pose owner: nobody (cameras unavailable: ") + why + ")",
		});
	for (const auto& other : otherDrivers)
		ExpectLog(other.name, HandOffLog([&] {
			Session s;
			s.Send(Controller);
			Load(other);
			s.Send(Controller); s.Send(Controller);
		}), {
			"Pose owner: Lighthouse calibration (cameras not connected)",
			std::string("Pose owner: Lighthouse calibration -> another driver (") +
				(other.reason == Reason::UpstreamSpaceSync ? "SpaceSync is loaded)" : "standalone QuestLHSync or LHSync is loaded)"),
		});
}

static void TestHeadsetChange()
{
	section("the headset the cameras are bound to is replaced");
	{
		Session s;
		engine->holding = true;
		expect(Passes(s, Controller, 1, ByCameras), "cameras align the first");
		s.steamvr.serial = "HEADSET-B";
		expect(Passes(s, Controller, 0, Untouched), "they get no poses from the second");
		expect(s.Is(State::Waiting, Reason::ProfilePending, Camera::RestartRequired) && !engine->relations, "its profile is pending, SteamVR restart needed, effects off");
		s.Policy(alignment::Method::Automatic, "HEADSET-B");
		s.Send(Controller); s.Calibrate();
		expect(Passes(s, Controller, 0, ByLighthouse) && s.Is(State::Lighthouse, Reason::None, Camera::RestartRequired), "with its profile, Automatic uses Lighthouse, cameras still out");
		s.Policy(alignment::Method::Cameras, "HEADSET-B");
		expect(Passes(s, Controller, 0, Untouched) && s.Is(State::Unavailable, Reason::CamerasUnavailable, Camera::RestartRequired), "with Cameras selected, nobody aligns");
		s.steamvr.serial = "HEADSET-A";
		expect(Passes(s, Controller, 0, Untouched) && s.Is(State::Waiting, Reason::ProfilePending, Camera::Available), "the first is back: no restart needed, its profile is pending");
		s.Policy(alignment::Method::Automatic, "HEADSET-A");
		expect(Passes(s, Controller, 1, ByCameras) && engine->relations, "cameras align it again");
	}

	section("the headset is replaced while Lighthouse stays in charge");
	{
		Session l;
		l.Policy(alignment::Method::Lighthouse, "HEADSET-A");
		l.Send(Controller); l.Calibrate();
		expect(Passes(l, Controller, 1, ByLighthouse), "calibrated for the first");
		l.steamvr.serial = "HEADSET-B";
		l.Policy(alignment::Method::Lighthouse, "HEADSET-B"); // before any pose, so the owner never changes
		expect(Passes(l, Controller, 0, Untouched) && l.Is(State::Lighthouse), "its calibration doesn't reach the second");
	}
}

static void TestEffects()
{
	section("camera effects stop without waiting for a pose");
	{
		Session s;
		engine->holding = true;
		s.Send(Controller);
		expect(engine->relations, "on");
		engine->looked = false;
		s.steamvr.serial = "HEADSET-B";
		s.Policy(alignment::Method::Automatic, "HEADSET-A"); // late, for the old headset
		expect(!engine->relations, "a profile becomes pending: off");
		qlhs::EngineEnabled(true);
		expect(!engine->relations && engine->gravity, "the worker can't turn them back on; gravity estimation goes on");
	}
	{
		Session s;
		engine->holding = true;
		s.Send(Controller);
		// The engine turns out to be bound to another headset, though this one never changed. So no profile is pending,
		// which would turn the effects off as well, and only the restart latch does.
		engine->bound = "HEADSET-X";
		s.Policy(alignment::Method::Automatic, "HEADSET-A");
		expect(s.Status().cameras == Camera::RestartRequired && !engine->relations, "the engine is bound to another headset: off");
		qlhs::EngineEnabled(true);
		expect(!engine->relations, "the worker can't turn them back on");
	}
	{
		Session s;
		engine->holding = true;
		s.driver->RunFrame();
		expect(engine->frames == 1, "SteamVR's frames reach the engine");
		Load(otherDrivers[0]);
		s.driver->RunFrame();
		expect(engine->frames == 1, "but not once another driver has loaded");
	}

	section("effects follow the method without waiting for a pose");
	{
		Session s;
		engine->holding = true;
		s.Send(Controller);
		s.Policy(alignment::Method::Lighthouse, "HEADSET-A");
		qlhs::EngineEnabled(true);
		expect(!engine->relations && engine->gravity, "Lighthouse calibration selected: off at the worker's next pass, gravity estimation goes on");
	}

	section("effects follow the settings and the owner");
	{
		Session s;
		qlhs::EngineEnabled(true);
		expect(!engine->relations && engine->gravity, "Lighthouse owns the poses: the worker can't turn base-station averaging on");
		engine->holding = true;
		qlhs::EngineEnabled(true);
		expect(engine->relations, "cameras own them: it can");
		engine->steady = engine->gravitySetting = false;
		s.Send(Controller);
		expect(!engine->relations && !engine->gravity, "both switched off in the settings: both off");
		engine->steady = engine->gravitySetting = engine->off = true;
		s.Send(Controller);
		expect(!engine->relations && !engine->gravity, "wired headset: both off");
	}
}

static void TestLocks()
{
	section("the engine's worker asks for the owner while the host holds its lock");
	Session s;
	engine->holding = true;
	std::future<Owner> asked;
	bool answered = false;
	// Inside delivery the host's lock is held. The worker asks with the engine's lock held.
	s.driver->DeliverDevicePose(Controller, In, [&](const vr::DriverPose_t&) {
		asked = std::async(std::launch::async, [] {
			std::lock_guard<std::recursive_mutex> l(engine->mutex);
			qlhs::EngineEnabled(true);
			return alignment::CurrentOwner();
		});
		answered = asked.wait_for(std::chrono::seconds(10)) == std::future_status::ready;
	});
	expect(answered && asked.get() == Owner::Camera, "it gets an answer without that lock");
}

static void TestEngineSetting()
{
	section("driver_spaceswitch.cameraEngine");
	const struct { const char* setting; bool lhsync; } cases[] = { { "", true }, { "lhsync", true }, { "questlhsync", false }, { "QuestLHSync", false }, { "typo", true } };
	for (const auto& c : cases)
	{
		engineSetting = c.setting;
		Session s;
		expect(engine->started && engine->isLHSync == c.lhsync, (std::string("\"") + c.setting + "\" starts " + (c.lhsync ? "LHSync" : "QuestLHSync")).c_str());
	}
}

static void TestEngineFails()
{
	section("the engine can't start");
	engineSetting = "LHSync";
	engineFails = true;
	{
		Session s;
		s.Send(Controller); s.Calibrate();
		expect(Passes(s, Controller, 0, ByLighthouse) && s.Is(State::Lighthouse, Reason::None, Camera::StartFailed), "Lighthouse aligns alone");
		s.Policy(alignment::Method::Cameras, "HEADSET-A");
		expect(Passes(s, Controller, 0, Untouched) && s.Is(State::Unavailable, Reason::CamerasUnavailable, Camera::StartFailed), "with Cameras selected, status says why nobody does");
		s.driver->RunFrame();
		s.driver->Cleanup();
		expect(!engine->frames && !engine->stopped, "nothing else is called");
	}
	engineFails = false;
}

int main(int argc, char** argv)
{
	std::setvbuf(stdout, nullptr, _IONBF, 0);
	if (argc != 4) { std::printf("usage: %s <standalone QuestLHSync DLL> <standalone LHSync DLL> <upstream SpaceSync DLL>\n", argv[0]); return 1; }
	for (int i = 0; i < 3; ++i) otherDrivers[i].dll = argv[i + 1];

	const char* tmp = std::getenv("TEST_TMPDIR");
	fakeAppData = (tmp ? std::filesystem::path(tmp) : std::filesystem::temp_directory_path()) / "camera_adapter_test";
	std::error_code ec;
	std::filesystem::remove_all(fakeAppData, ec);
	// SteamVR's list of drivers, with no standalone QuestLHSync installed.
	std::filesystem::create_directories(fakeAppData / "openvr");
	std::filesystem::create_directories(fakeAppData / "steamvr/drivers");
	std::ofstream(fakeAppData / "openvr/openvrpaths.vrpath") << "{\"runtime\":[\"" << (fakeAppData / "steamvr").generic_string() << "\"],\"external_drivers\":[]}";
	std::filesystem::current_path(fakeAppData); // the universe probe logs to the working directory

	// The same rules hold whichever engine runs.
	for (const char* setting : { "", "QuestLHSync" })
	{
		std::printf("\n==== cameraEngine: \"%s\"\n", setting);
		engineSetting = setting;
		TestOnePass();
		TestNoPass();
		TestTakeover();
		TestBothOtherDrivers();
		TestHandOff();
		TestLog();
		TestHeadsetsCamerasCannotUse();
		TestHeadsetChange();
		TestEffects();
		TestLocks();
	}
	TestEngineSetting();
	TestEngineFails();

	std::printf("%s (%d failure%s)\n", failures ? "FAILED" : "PASSED", failures, failures == 1 ? "" : "s");
	return failures ? 1 : 0;
}
