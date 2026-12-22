// SPDX-License-Identifier: AGPL-3.0-only
// The driver's surroundings, for tests that compile its real source: SteamVR, the hooks, the camera engine,
// the clock and the local app data folder. Include it once, in the test's .cpp, before anything else.
//
// ServerTrackedDeviceProvider.cpp and LighthouseEngine.cpp are compiled in here, as the clock and folder are replaced by
// the macros below and so only reach code included after them. If part of either moves to another .cpp, include
// that here too. Compiled separately it would use the real ones.
//
// IPCServer is left to the test: a stub where the pipe doesn't matter, the real one otherwise.
// Logging goes to NUL, or to stdout when DRIVER_TEST_LOG is set. A test may open LogFile itself first.

#pragma once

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
#include "src/driver/LighthouseEngine.cpp"
#include "src/driver/ServerTrackedDeviceProvider.cpp"
#undef QueryPerformanceCounter
#undef QueryPerformanceFrequency
#undef SHGetKnownFolderPath

#include <cstdlib>
#include <cstring>
#include <map>
#include <string>

// --- Fakes ---

const char* BuildCommit() { return "unstamped"; } // not //:build_stamp, which changes with every commit

FILE* LogFile = nullptr;
void OpenLogFile() { if (!LogFile) LogFile = std::getenv("DRIVER_TEST_LOG") ? stdout : std::fopen("NUL", "w"); }
void CloseLogFile() { }
tm TimeForLog() { return {}; }
void LogFlush() { std::fflush(LogFile); }

bool InjectHooks(vr::IVRDriverContext*) { return true; }
bool EnsurePoseHooks(vr::IVRDriverContext*) { return true; }
void DisableHooks() { }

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
