// SPDX-License-Identifier: AGPL-3.0-only

#include "Logging.h"
#include "Hooking.h"
#include "InterfaceHookInjector.h"
#include "ServerTrackedDeviceProvider.h"
#include "Main.h"
#include <atomic>
#include <mutex>

static std::atomic<bool> stopping{false};
static std::mutex hookAdministration;

static Hook<void*(*)(void*, const char *, vr::EVRInitError *)>
	GetGenericInterfaceHook("IVRDriverContext::GetGenericInterface");

static Hook<void(*)(void*, uint32_t, const vr::DriverPose_t &, uint32_t)>
	TrackedDevicePoseUpdatedHook005("IVRServerDriverHost005::TrackedDevicePoseUpdated");

static Hook<void(*)(void*, uint32_t, const vr::DriverPose_t &, uint32_t)>
	TrackedDevicePoseUpdatedHook006("IVRServerDriverHost006::TrackedDevicePoseUpdated");

static void DetourTrackedDevicePoseUpdated005(void* _this, uint32_t unWhichDevice, const vr::DriverPose_t &newPose, uint32_t unPoseStructSize)
{
	if (stopping.load() || sizeof(vr::DriverPose_t) != unPoseStructSize)
	{
		TrackedDevicePoseUpdatedHook005.originalFunc(_this, unWhichDevice, newPose, unPoseStructSize);
		return;
	}
	g_server.DeliverDevicePose(unWhichDevice, newPose, [&](const vr::DriverPose_t& pose) {
		TrackedDevicePoseUpdatedHook005.originalFunc(_this, unWhichDevice, pose, unPoseStructSize);
	});
}

static void DetourTrackedDevicePoseUpdated006(void* _this, uint32_t unWhichDevice, const vr::DriverPose_t &newPose, uint32_t unPoseStructSize)
{
	if (stopping.load() || sizeof(vr::DriverPose_t) != unPoseStructSize)
	{
		TrackedDevicePoseUpdatedHook006.originalFunc(_this, unWhichDevice, newPose, unPoseStructSize);
		return;
	}
	g_server.DeliverDevicePose(unWhichDevice, newPose, [&](const vr::DriverPose_t& pose) {
		TrackedDevicePoseUpdatedHook006.originalFunc(_this, unWhichDevice, pose, unPoseStructSize);
	});
}

static bool pose005Ready = false, pose006Ready = false;

static void *DetourGetGenericInterface(void* _this, const char *pchInterfaceVersion, vr::EVRInitError *peError)
{
	if (stopping.load()) return GetGenericInterfaceHook.originalFunc(_this, pchInterfaceVersion, peError);
	TRACE("ServerTrackedDeviceProvider::DetourGetGenericInterface(%s)", pchInterfaceVersion);
	auto originalInterface = GetGenericInterfaceHook.originalFunc(_this, pchInterfaceVersion, peError);

	std::lock_guard<std::mutex> administration(hookAdministration);
	if (stopping.load()) return originalInterface;
	std::string iface(pchInterfaceVersion);
	if (originalInterface && iface == "IVRServerDriverHost_005")
	{
		if (!IHook::Exists(TrackedDevicePoseUpdatedHook005.name))
		{
			pose005Ready = TrackedDevicePoseUpdatedHook006.MatchesTarget(originalInterface, 1);
			if (!pose005Ready && TrackedDevicePoseUpdatedHook005.CreateHookInObjectVTable(originalInterface, 1, &DetourTrackedDevicePoseUpdated005)) {
				IHook::Register(&TrackedDevicePoseUpdatedHook005); pose005Ready = true;
			}
		}
	}
	else if (originalInterface && iface == "IVRServerDriverHost_006")
	{
		if (!IHook::Exists(TrackedDevicePoseUpdatedHook006.name))
		{
			pose006Ready = TrackedDevicePoseUpdatedHook005.MatchesTarget(originalInterface, 1);
			if (!pose006Ready && TrackedDevicePoseUpdatedHook006.CreateHookInObjectVTable(originalInterface, 1, &DetourTrackedDevicePoseUpdated006)) {
				IHook::Register(&TrackedDevicePoseUpdatedHook006); pose006Ready = true;
			}
		}
	}

	return originalInterface;
}

bool InjectHooks(vr::IVRDriverContext *pDriverContext)
{
	// Retained trampolines can branch back into this module after Cleanup.
	HMODULE pinned;
	if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
		reinterpret_cast<LPCWSTR>(&InjectHooks), &pinned)) return false;
	auto err = MH_Initialize();
	if (err == MH_OK)
	{
		if (!GetGenericInterfaceHook.CreateHookInObjectVTable(pDriverContext, 0, &DetourGetGenericInterface)) { MH_Uninitialize(); return false; }
		IHook::Register(&GetGenericInterfaceHook);
		return true;
	}
	else
	{
		LOG("MH_Initialize error: %s", MH_StatusToString(err));
		return false;
	}
}

bool EnsurePoseHooks(vr::IVRDriverContext* context)
{
	vr::EVRInitError error;
	auto host005 = context->GetGenericInterface("IVRServerDriverHost_005", &error);
	auto host006 = context->GetGenericInterface("IVRServerDriverHost_006", &error);
	return (host005 || host006) && (!host005 || pose005Ready) && (!host006 || pose006Ready);
}

void DisableHooks()
{
	stopping = true;
	std::lock_guard<std::mutex> administration(hookAdministration);
	IHook::DestroyAll();
	// Do not MH_Uninitialize: it frees trampolines used by in-flight callbacks.
}
