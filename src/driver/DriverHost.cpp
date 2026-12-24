// SPDX-License-Identifier: AGPL-3.0-only
// Modified by Shinyflvres, 2026-08-23. Part of SpaceSync, a modified version of OpenVR-SpaceOverride by Nyabsi (AGPL-3.0). See NOTICE.md

#include "DriverHost.h"
#include "Logging.h"
#include "InterfaceHookInjector.h"

#include "BuildStamp.h"
#include "Version.h"

#include <cstring>

vr::EVRInitError DriverHost::Init(vr::IVRDriverContext* pDriverContext)
{
	TRACE("DriverHost::Init()");
	VR_INIT_SERVER_DRIVER_CONTEXT(pDriverContext);

	OpenLogFile();
	LOG(BRAND_NAME " driver " SPACECAL_VERSION_STRING " (%s) loaded", BuildCommit());
	lighthouse.Init();

	if (!InjectHooks(pDriverContext)) return vr::VRInitError_Driver_Failed;
	// Install eagerly too: lighthouse may already have cached the host before our context hook.
	if (!EnsurePoseHooks(pDriverContext)) {
		LOG("Pose hooks unavailable; refusing to initialise alignment engines");
		DisableHooks();
		return vr::VRInitError_Driver_Failed;
	}
	qlhs::Init(pDriverContext);
	server.Run();

	return vr::VRInitError_None;
}

void DriverHost::Cleanup()
{
	LOG(BRAND_NAME " driver unloaded");

	TRACE("DriverHost::Cleanup()");
	server.Stop();
	std::lock_guard<std::recursive_mutex> alignmentGuard(alignmentMutex);
	shuttingDown = true;
	qlhs::Cleanup();
	lighthouse.Cleanup();
	DisableHooks();
	CloseLogFile();
	VR_CLEANUP_SERVER_DRIVER_CONTEXT();
}

void DriverHost::SetDeviceTransform(const protocol::SetDeviceTransform& newTransform)
{
	std::lock_guard<std::recursive_mutex> alignmentGuard(alignmentMutex);
	UpdatePoseOwner(alignment::CurrentOwner());
	lighthouse.SetDeviceTransform(newTransform);
}

void DriverHost::SetHmdTracker(const protocol::SetHmdTracker& cmd)
{
	std::lock_guard<std::recursive_mutex> alignmentGuard(alignmentMutex);
	UpdatePoseOwner(alignment::CurrentOwner());
	lighthouse.SetHmdTracker(cmd);
}

void DriverHost::SetSlamSync(const protocol::SetSlamSync& cmd)
{
	std::lock_guard<std::recursive_mutex> alignmentGuard(alignmentMutex);
	UpdatePoseOwner(alignment::CurrentOwner());
	lighthouse.SetSlamSync(cmd);
}

void DriverHost::SetOneEuro(const protocol::SetOneEuro& cmd)
{
	std::lock_guard<std::recursive_mutex> alignmentGuard(alignmentMutex);
	lighthouse.SetOneEuro(cmd);
}

void DriverHost::SetUniverseLock(const protocol::SetUniverseLock& cmd)
{
	std::lock_guard<std::recursive_mutex> alignmentGuard(alignmentMutex);
	UpdatePoseOwner(alignment::CurrentOwner());
	lighthouse.SetUniverseLock(cmd);
}

bool DriverHost::ObserveHeadset() {
 auto c = vr::VRProperties()->TrackedDeviceToPropertyContainer(0);
 auto read = [&](vr::ETrackedDeviceProperty property, std::string& value) {
  char buffer[256]{};
  vr::ETrackedPropertyError error = vr::TrackedProp_Success;
  auto size = vr::VRProperties()->GetStringProperty(c, property, buffer, sizeof buffer, &error);
  if (error != vr::TrackedProp_Success || !size || size > sizeof buffer || !buffer[0]) return false;
  value = buffer;
  return true;
 };
 std::string serial, model, system;
 bool serialOK = read(vr::Prop_SerialNumber_String, serial);
 bool modelOK = read(vr::Prop_ModelNumber_String, model);
 bool systemOK = read(vr::Prop_TrackingSystemName_String, system);
 bool changed = headsetIdentity.Observe(serial, model, system, serialOK && modelOK && systemOK);
 // Every distinct observation is logged: identity decides whether cameras need a SteamVR restart.
 static std::string lastSeen;
 std::string seen = serial + " | " + model + " | " + system;
 if (seen != lastSeen) {
  lastSeen = seen;
  LOG("Headset identity: serial '%s', model '%s', system '%s'%s", serial.c_str(), model.c_str(), system.c_str(),
      changed ? " (changed)" : "");
 }
 qlhs::HeadsetObserved(serialOK ? serial : std::string(), changed);
 if (changed) headsetResetPending = true;
 alignment::SetProfilePending(headsetIdentity.pending);
 return changed;
}
void DriverHost::SetAlignmentPolicy(const protocol::AlignmentPolicy& policy) {
 std::lock_guard<std::recursive_mutex> guard(alignmentMutex);
 ObserveHeadset();
 // Any NUL ends the serial: debug builds of strncpy_s fill the rest of the buffer with 0xFE.
 if (!std::memchr(policy.serial, 0, sizeof policy.serial) || !headsetIdentity.Accepts(policy.serial)) return;
 if ((unsigned)policy.method > 2) return;
 alignment::SetMethod(static_cast<alignment::Method>(policy.method));
 headsetIdentity.pending = false;
 alignment::SetProfilePending(false);
}
// They are cast from one to the other. The protocol still names Lighthouse calibration SpaceSync.
template<class A, class B> constexpr bool SameValue(A a, B b) { return static_cast<int>(a) == static_cast<int>(b); }
static_assert(SameValue(protocol::AlignmentMethod::Automatic, alignment::Method::Automatic) &&
	SameValue(protocol::AlignmentMethod::Cameras, alignment::Method::Cameras) &&
	SameValue(protocol::AlignmentMethod::SpaceSync, alignment::Method::Lighthouse), "AlignmentMethod mirrors alignment::Method");
static_assert(SameValue(protocol::AlignmentOwner::Nobody, alignment::Owner::Nobody) &&
	SameValue(protocol::AlignmentOwner::SpaceSync, alignment::Owner::Lighthouse) &&
	SameValue(protocol::AlignmentOwner::Camera, alignment::Owner::Camera) &&
	SameValue(protocol::AlignmentOwner::External, alignment::Owner::External), "AlignmentOwner mirrors alignment::Owner");
static_assert(SameValue(protocol::YieldReason::None, alignment::Yield::None) &&
	SameValue(protocol::YieldReason::StandaloneQuestLHSync, alignment::Yield::StandaloneQuestLHSync) &&
	SameValue(protocol::YieldReason::UpstreamSpaceSync, alignment::Yield::UpstreamSpaceSync), "YieldReason mirrors alignment::Yield");

void DriverHost::GetStatus(protocol::DriverStatus& status)
{
 std::lock_guard<std::recursive_mutex> guard(alignmentMutex);
 // Or it would report the new owner along with the alignment of the old one. Read once: cameras can change it any time.
 const auto owner = alignment::CurrentOwner();
 UpdatePoseOwner(owner);
 status.yieldReason = static_cast<protocol::YieldReason>(alignment::CurrentYield());
 status.alignmentOwner = static_cast<protocol::AlignmentOwner>(owner);
 status.cameraInitReason = static_cast<int>(qlhs::Reason());
 status.cameraRestartRequired = qlhs::RestartRequired();
 lighthouse.GetStatus(status);
}

void DriverHost::UpdatePoseOwner(alignment::Owner owner)
{
 bool changedHeadset = headsetResetPending; headsetResetPending = false;
 // Identity changes reset state even when Lighthouse stays the alignment owner.
 if (owner != poseOwner || changedHeadset) lighthouse.OwnershipChanged(owner == alignment::Owner::Lighthouse, changedHeadset);
 poseOwner = owner;
}

void DriverHost::RouteDevicePose(uint32_t id, vr::DriverPose_t& pose)
{
 std::lock_guard<std::recursive_mutex> guard(alignmentMutex);
 if (shuttingDown) return;
 ObserveHeadset();
 auto owner = alignment::CurrentOwner();
 // Before the cameras can change the pose. Another driver may already have changed it, so not then.
 if (owner != alignment::Owner::External) lighthouse.ObserveDevicePose(id, pose);
 if (owner != alignment::Owner::External && !headsetIdentity.pending) owner = qlhs::Pose(id, pose);
 UpdatePoseOwner(owner);
 if (owner == alignment::Owner::Lighthouse) lighthouse.HandleDevicePoseUpdated(id, pose);
}
