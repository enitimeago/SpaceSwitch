// SPDX-License-Identifier: AGPL-3.0-only
// Characterization tests for the driver's end of the pipe: the real IPCServer and ServerTrackedDeviceProvider,
// sent raw messages the way an overlay, or one built with another protocol layout, would send them. They go
// only through the pipe, so they should keep holding when the host is restructured (docs/architecture.md).
// The overlay's side of the handshake is in IPCHandshakeTest.cpp.
//
// The server runs on a pipe of its own, named after this process, so neither a SteamVR running on this machine
// nor another run of this test is touched. The rest of the driver's surroundings are the fakes from
// FakeDriverHost.h.

#include "tests/FakeDriverHost.h"

static const char* TestPipeName()
{
	static const std::string name = "\\\\.\\pipe\\SpaceSwitchDriverIPCTest-" + std::to_string(GetCurrentProcessId());
	return name.c_str();
}
#undef SPACESYNC_PIPE_NAME
#define SPACESYNC_PIPE_NAME TestPipeName() // the server passes it through TEXT(), which leaves it alone in ANSI builds
#include "src/driver/IPCServer.cpp"

#include <algorithm>
#include <fstream>
#include <memory>
#include <sstream>
#include <vector>

// --- Checks ---

static int failures = 0;
static void section(const char* name) { std::printf("\n== %s\n", name); }
static void expect(bool ok, const char* what)
{
	std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
	if (!ok) ++failures;
}

static std::filesystem::path logPath;
static std::string LogText()
{
	std::ifstream f(logPath, std::ios::binary);
	std::stringstream text;
	text << f.rdbuf();
	return text.str();
}
static int Count(const std::string& text, const std::string& what)
{
	int n = 0;
	for (size_t at = text.find(what); at != std::string::npos; at = text.find(what, at + what.size())) ++n;
	return n;
}

// --- The overlay's end ---

// A client that sends exactly the bytes it is given. Every wait gives up after a few seconds, so a driver that
// never answers fails the test instead of hanging it.
struct Client
{
	static constexpr DWORD Timeout = 5000;
	HANDLE pipe = INVALID_HANDLE_VALUE;

	Client() = default;
	Client(const Client&) = delete;
	Client& operator=(const Client&) = delete;
	~Client() { Close(); }

	// Waits for the server to create the pipe, as its thread may not have started yet.
	bool Connect()
	{
		const ULONGLONG until = GetTickCount64() + Timeout;
		while (GetTickCount64() < until)
		{
			pipe = CreateFileA(SPACESYNC_PIPE_NAME, GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
			if (pipe != INVALID_HANDLE_VALUE)
			{
				DWORD mode = PIPE_READMODE_MESSAGE;
				return SetNamedPipeHandleState(pipe, &mode, nullptr, nullptr) != 0;
			}
			if (GetLastError() == ERROR_PIPE_BUSY) WaitNamedPipeA(SPACESYNC_PIPE_NAME, 100);
			else Sleep(10);
		}
		return false;
	}
	void Close()
	{
		if (pipe != INVALID_HANDLE_VALUE) CloseHandle(pipe);
		pipe = INVALID_HANDLE_VALUE;
	}

	// ERROR_SUCCESS, the call's error, or WAIT_TIMEOUT.
	DWORD Io(bool write, void* buffer, DWORD size, DWORD& bytes)
	{
		OVERLAPPED o = {};
		o.hEvent = CreateEventA(nullptr, TRUE, FALSE, nullptr);
		bytes = 0;
		const BOOL done = write ? WriteFile(pipe, buffer, size, nullptr, &o) : ReadFile(pipe, buffer, size, nullptr, &o);
		DWORD error = done ? ERROR_SUCCESS : GetLastError();
		if (done || error == ERROR_IO_PENDING)
		{
			if (WaitForSingleObject(o.hEvent, Timeout) == WAIT_OBJECT_0)
				error = GetOverlappedResult(pipe, &o, &bytes, FALSE) ? ERROR_SUCCESS : GetLastError();
			else
			{
				CancelIoEx(pipe, &o);
				GetOverlappedResult(pipe, &o, &bytes, TRUE);
				error = WAIT_TIMEOUT;
			}
		}
		CloseHandle(o.hEvent);
		return error;
	}

	struct Reply
	{
		DWORD error = ERROR_SUCCESS; // of the write, or else of the read
		DWORD bytes = 0;
		protocol::Response response;

		bool Is(protocol::ResponseType type) const { return error == ERROR_SUCCESS && bytes == sizeof response && response.type == type; }
		bool Dropped() const { return error == ERROR_BROKEN_PIPE || error == ERROR_PIPE_NOT_CONNECTED || error == ERROR_NO_DATA; }
	};

	// Sends the first `size` bytes of `request` as one message, padded with zeros past its end, and reads
	// the answer into a buffer larger than any Response.
	Reply Send(const protocol::Request& request, DWORD size = sizeof(protocol::Request))
	{
		std::vector<char> message(std::max<DWORD>(size, 1), 0);
		std::memcpy(message.data(), &request, std::min<size_t>(size, sizeof request));
		Reply r;
		DWORD written = 0;
		r.error = Io(true, message.data(), size, written);
		if (r.error != ERROR_SUCCESS) return r;
		char answer[2 * sizeof(protocol::Response)] = {};
		r.error = Io(false, answer, sizeof answer, r.bytes);
		std::memcpy(&r.response, answer, sizeof r.response);
		return r;
	}
	Reply Send(protocol::RequestType type) { return Send(protocol::Request(type)); }
};

// --- The driver ---

// One SteamVR session with a freshly loaded driver, which starts its pipe server.
struct Driver
{
	FakeSteamVR steamvr;
	std::unique_ptr<ServerTrackedDeviceProvider> provider;

	Driver()
	{
		qlhs::Reset();
		fakeTicks += 1000000;
		vr::CleanupDriverContext(); // forget the previous session's SteamVR
		provider = std::make_unique<ServerTrackedDeviceProvider>();
		if (provider->Init(&steamvr) != vr::VRInitError_None)
		{
			std::printf("FAIL driver did not initialise\n");
			std::exit(1);
		}
	}
};

static protocol::Request Policy(protocol::AlignmentMethod method, const char* serial = "HEADSET-A")
{
	protocol::Request r(protocol::RequestAlignmentPolicy);
	std::memset(&r.alignmentPolicy, 0, sizeof r.alignmentPolicy);
	r.alignmentPolicy.method = method;
	std::memcpy(r.alignmentPolicy.serial, serial, std::strlen(serial) + 1); // strcpy_s fills the rest with 0xFE in debug builds
	return r;
}

static const DWORD Whole = sizeof(protocol::Request);
static const DWORD JustType = sizeof(protocol::RequestType);

// --- Tests ---

static void TestWholeRequests(Client& c)
{
	section("whole requests");
	Client::Reply r = c.Send(protocol::RequestHandshake);
	expect(r.Is(protocol::ResponseHandshake) && r.response.protocol.version == protocol::Version, "handshake: the driver's protocol version");
	r = c.Send(protocol::RequestGetStatus);
	expect(r.Is(protocol::ResponseStatus) && r.response.status.alignmentOwner == protocol::AlignmentOwner::SpaceSync, "status, from the provider");
	r = c.Send(Policy(protocol::AlignmentMethod::Cameras));
	expect(r.Is(protocol::ResponseSuccess) && qlhs::method == alignment::Method::Cameras, "alignment policy: reaches the provider");
	r = c.Send(Policy(protocol::AlignmentMethod::SpaceSync, "HEADSET-B"));
	expect(r.Is(protocol::ResponseSuccess) && qlhs::method == alignment::Method::Cameras, "one the provider ignores (another headset's policy) still succeeds");
}

// Each command, sent whole, reaches its own handler: something only that command changes is checked.
static const uint32_t Controller = 5, HeadTracker = 3;
static vr::DriverPose_t PoseAt(double x)
{
	vr::DriverPose_t p = {};
	p.qWorldFromDriverRotation = p.qDriverFromHeadRotation = p.qRotation = { 1, 0, 0, 0 };
	p.vecPosition[0] = x;
	p.result = vr::TrackingResult_Running_OK;
	p.poseIsValid = p.deviceIsConnected = true;
	return p;
}
// Where SteamVR puts the device, for poses without rotations; NaN if nothing is delivered.
static vr::HmdVector3d_t Delivered(Driver& driver, uint32_t id, double x)
{
	fakeTicks += 11111;
	vr::HmdVector3d_t at = { NAN, NAN, NAN };
	driver.provider->DeliverDevicePose(id, PoseAt(x), [&](const vr::DriverPose_t& p) {
		for (int i = 0; i < 3; ++i) at.v[i] = p.vecWorldFromDriverTranslation[i] + p.vecPosition[i];
	});
	return at;
}
static protocol::Request Smoothing(double amount)
{
	protocol::Request r(protocol::RequestSetOneEuro);
	std::memset(&r.setOneEuro, 0, sizeof r.setOneEuro);
	r.setOneEuro.head = { 5.0, 0.8, 1.0 };
	r.setOneEuro.drift = { 3.0, 1.3, 0.6 };
	r.setOneEuro.deviceSmoothing = amount;
	r.setOneEuro.latencyCompensation = 0.0;
	return r;
}

static void TestEveryCommand(Client& c, Driver& driver)
{
	section("every command, sent whole");
	protocol::Request r(protocol::RequestSetDeviceTransform);
	r.setDeviceTransform = protocol::SetDeviceTransform(Controller, true, { 1.0, 2.0, 3.0 }, { 1, 0, 0, 0 }, 1.0);
	expect(c.Send(r).Is(protocol::ResponseSuccess), "device transform: answered");
	vr::HmdVector3d_t at = Delivered(driver, Controller, 0.0);
	expect(std::abs(at.v[0] - 1.0) < 1e-9 && std::abs(at.v[1] - 2.0) < 1e-9 && std::abs(at.v[2] - 3.0) < 1e-9, "and the device moves by it");

	expect(c.Send(Smoothing(100)).Is(protocol::ResponseSuccess), "filters: answered");
	Delivered(driver, Controller, 0.0);
	expect(std::abs(Delivered(driver, Controller, 0.01).v[0] - 1.01) > 1e-3, "and device smoothing delays a 1 cm step");
	expect(c.Send(Smoothing(0)).Is(protocol::ResponseSuccess), "off again");
	Delivered(driver, Controller, 0.0);
	expect(std::abs(Delivered(driver, Controller, 0.01).v[0] - 1.01) < 1e-9, "and the step passes straight through");

	r = protocol::Request(protocol::RequestSetHmdTracker);
	std::memset(&r.setHmdTracker, 0, sizeof r.setHmdTracker);
	r.setHmdTracker.hmdID = 0;
	r.setHmdTracker.trackerID = HeadTracker;
	r.setHmdTracker.enabled = r.setHmdTracker.slamFallback = r.setHmdTracker.followSlamHmd = r.setHmdTracker.hideHeadTracker = true;
	r.setHmdTracker.predictionTime = 1.0f;
	r.setHmdTracker.offsetRotation = r.setHmdTracker.calibrationRotation = { 1, 0, 0, 0 };
	r.setHmdTracker.calibrationScale = r.setHmdTracker.hmdScale = 1.0;
	r.setHmdTracker.stayHipID = vr::k_unTrackedDeviceIndexInvalid;
	expect(c.Send(r).Is(protocol::ResponseSuccess), "head tracker: answered");
	expect(std::abs(Delivered(driver, HeadTracker, 0.0).v[1] - 9001.0) < 1e-6, "and hiding it parks it 9001 m up");

	r = protocol::Request(protocol::RequestSetUniverseLock);
	r.setUniverseLock = { true, false, 0 };
	expect(c.Send(r).Is(protocol::ResponseSuccess), "base station lock: answered");
	Client::Reply status = c.Send(protocol::RequestGetStatus);
	expect(status.Is(protocol::ResponseStatus) && status.response.status.lockState == 1, "and status shows it on, nothing locked yet");

	// Its effect needs drift tracking running, which DriverPosePathTest sets up.
	r = protocol::Request(protocol::RequestSetSlamSync);
	r.setSlamSync = { Controller, true };
	expect(c.Send(r).Is(protocol::ResponseSuccess), "headset-tracked device: answered");
}

static void TestHandshakeAsJustItsType(Client& c)
{
	section("a handshake sent as just its type");
	// How every overlay since the handshake fix sends it, so a driver with any Request size can answer.
	Client::Reply r = c.Send(protocol::Request(protocol::RequestHandshake), JustType);
	expect(r.Is(protocol::ResponseHandshake) && r.response.protocol.version == protocol::Version, "answered with the version");
	r = c.Send(protocol::Request(protocol::RequestHandshake), JustType + 6);
	expect(r.Is(protocol::ResponseHandshake), "and with a few bytes more");
	// Older overlays send a whole Request of their own size, which may be larger, to learn the version.
	r = c.Send(protocol::Request(protocol::RequestHandshake), Whole + 64);
	expect(r.Is(protocol::ResponseHandshake) && r.response.protocol.version == protocol::Version, "an older overlay's whole handshake, longer than ours: answered");
	expect(c.Send(protocol::RequestGetStatus).Is(protocol::ResponseStatus), "once: the next answer is the next request's");
}

static void TestPartialRequests(Client& c)
{
	section("partial and longer requests are rejected");
	// The request buffer still holds the previous whole request: a policy for cameras. Were a short request
	// handled, it would apply that again.
	expect(c.Send(Policy(protocol::AlignmentMethod::Cameras)).Is(protocol::ResponseSuccess), "a whole policy first");
	qlhs::method = alignment::Method::Automatic;
	Client::Reply r = c.Send(Policy(protocol::AlignmentMethod::Cameras), JustType);
	expect(r.Is(protocol::ResponseInvalid), "just a command's type: ResponseInvalid");
	expect(qlhs::method == alignment::Method::Automatic, "and the bytes left from the previous request are not applied");
	r = c.Send(Policy(protocol::AlignmentMethod::Cameras), Whole - 1);
	expect(r.Is(protocol::ResponseInvalid) && qlhs::method == alignment::Method::Automatic, "one byte short: rejected too");
	expect(c.Send(protocol::Request(protocol::RequestHandshake), JustType - 1).Is(protocol::ResponseInvalid), "less than a type: rejected");
	r = c.Send(Policy(protocol::AlignmentMethod::Cameras), Whole + 1);
	expect(r.Is(protocol::ResponseInvalid) && qlhs::method == alignment::Method::Automatic, "one byte too long: rejected, not applied with our layout");
	expect(c.Send(protocol::RequestGetStatus).Is(protocol::ResponseStatus), "once: the next answer is the next request's");

	bool all = true;
	for (int type = protocol::RequestSetDeviceTransform; type <= protocol::RequestAlignmentPolicy; ++type)
		all = all && c.Send(protocol::Request(protocol::RequestType(type)), Whole - 4).Is(protocol::ResponseInvalid);
	expect(all, "every request but the handshake, short by 4 bytes: rejected");

	expect(c.Send(protocol::RequestGetStatus).Is(protocol::ResponseStatus), "the connection still works afterwards");
}

static void TestUnknownRequests(Client& c)
{
	section("unknown requests");
	expect(c.Send(protocol::RequestGetStatus).Is(protocol::ResponseStatus), "status first");
	expect(c.Send(protocol::RequestType(99)).Is(protocol::ResponseInvalid), "an unknown type: ResponseInvalid, not the previous answer");
	expect(c.Send(protocol::RequestInvalid).Is(protocol::ResponseInvalid), "RequestInvalid: ResponseInvalid");
	expect(c.Send(protocol::RequestHandshake).Is(protocol::ResponseHandshake), "the connection still works afterwards");
}

static void TestDroppedConnections()
{
	section("requests that drop the connection");
	{
		Client c;
		expect(c.Connect(), "connected");
		expect(c.Send(protocol::Request(protocol::RequestGetStatus), 4097).Dropped(), "a message longer than 4 KiB");
	}
	{
		Client c;
		expect(c.Connect(), "connected");
		expect(c.Send(protocol::Request(protocol::RequestGetStatus), 0).Dropped(), "an empty message");
	}
	Client c;
	expect(c.Connect() && c.Send(protocol::RequestHandshake).Is(protocol::ResponseHandshake), "the driver still takes new connections");
}

static void TestClients()
{
	section("several clients");
	Client a, b;
	expect(a.Connect() && b.Connect(), "two connected at once");
	bool all = true;
	for (int i = 0; i < 5; ++i)
		all = all && a.Send(protocol::RequestGetStatus).Is(protocol::ResponseStatus) && b.Send(protocol::RequestHandshake).Is(protocol::ResponseHandshake);
	expect(all, "each gets its own answers");
	a.Close();
	expect(b.Send(protocol::RequestGetStatus).Is(protocol::ResponseStatus), "one leaving doesn't affect the other");
}

static void TestLog(const std::string& log)
{
	section("log");
	const std::string rejected = "IPC request of 4 bytes rejected, expected " + std::to_string(sizeof(protocol::Request));
	expect(Count(log, rejected) == 1, "a rejection is logged with its size");
	expect(Count(log, "rejected, expected") == 1, "only once, however many follow");
	expect(Count(log, "IPC message longer than 4096 bytes, disconnecting the client") == 1, "longer than 4 KiB: logged");
	expect(Count(log, "Invalid IPC request: 99") == 1, "an unknown type: logged");
	expect(Count(log, "IPC client disconnecting normally") >= 3, "clients that close are logged as leaving normally");
}

static void TestShutdown()
{
	section("shutdown");
	Driver driver;
	Client a, b;
	expect(a.Connect() && b.Connect(), "two clients connected");
	expect(a.Send(protocol::RequestHandshake).Is(protocol::ResponseHandshake), "and answered");
	driver.provider->Cleanup();
	expect(a.Send(protocol::RequestHandshake).Dropped() && b.Send(protocol::RequestHandshake).Dropped(), "unloading the driver drops both");
	Client late;
	const HANDLE pipe = CreateFileA(SPACESYNC_PIPE_NAME, GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
	const DWORD error = GetLastError();
	if (pipe != INVALID_HANDLE_VALUE) CloseHandle(pipe);
	expect(pipe == INVALID_HANDLE_VALUE && error == ERROR_FILE_NOT_FOUND, "and nothing listens on the pipe afterwards");

	Driver again;
	expect(late.Connect() && late.Send(protocol::RequestHandshake).Is(protocol::ResponseHandshake), "a driver loaded after it answers");
}

static void TestUnloadRightAfterLoad()
{
	section("unloading straight after loading");
	// Before the pipe thread has started, most times. A failure here is a crash or a hang, not a FAIL line.
	for (int i = 0; i < 50; ++i)
	{
		Driver driver;
		if (i % 2) driver.provider->Cleanup(); // else only destroyed, which stops the server too
	}
	expect(true, "50 drivers unloaded, half without Cleanup");
}

int main()
{
	std::setvbuf(stdout, nullptr, _IONBF, 0);
	const char* tmp = std::getenv("TEST_TMPDIR");
	fakeAppData = (tmp ? std::filesystem::path(tmp) : std::filesystem::temp_directory_path()) / "driver_ipc_test";
	std::error_code ec;
	std::filesystem::remove_all(fakeAppData, ec); // only Bazel starts with an empty folder
	std::filesystem::create_directories(fakeAppData);
	std::filesystem::current_path(fakeAppData); // the universe probe logs to the working directory
	logPath = fakeAppData / "driver.log";
	LogFile = std::fopen(logPath.string().c_str(), "w");

	{
		Driver driver;
		{
			Client c;
			expect(c.Connect(), "an overlay can connect");
			TestWholeRequests(c);
			TestEveryCommand(c, driver);
			TestHandshakeAsJustItsType(c);
			TestPartialRequests(c);
			TestUnknownRequests(c);
		}
		TestDroppedConnections();
		TestClients();
		Client wait; // the driver logs a leaving client after it has gone; one more round trip lets it catch up
		wait.Connect();
		wait.Send(protocol::RequestHandshake);
		TestLog(LogText());
	}
	TestShutdown();
	TestUnloadRightAfterLoad();
	expect(Count(LogText(), "error: 995") == 0, "unloading with clients connected logs no cancelled reads as errors");
	expect(Count(LogText(), "IPC clients still busy") == 0, "and each client closed itself, without the 2 s fallback");

	if (failures) std::printf("\n== driver log\n%s", LogText().c_str());
	std::printf("%s (%d failure%s)\n", failures ? "FAILED" : "PASSED", failures, failures == 1 ? "" : "s");
	return failures ? 1 : 0;
}
