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
static const char* MethodName(alignment::Method method) {
 switch (method) {
  case alignment::Method::Automatic: return "Automatic";
  case alignment::Method::Cameras: return "Cameras";
  case alignment::Method::Lighthouse: return "Lighthouse calibration";
 }
 return "unknown";
}
static const char* OwnerName(alignment::Owner owner) {
 switch (owner) {
  case alignment::Owner::Nobody: return "nobody";
  case alignment::Owner::Lighthouse: return "Lighthouse calibration";
  case alignment::Owner::Camera: return "cameras";
  case alignment::Owner::External: return "another driver";
 }
 return "unknown";
}
static const char* CamerasNotUsed(alignment::CameraAvailability cameras) {
 using enum alignment::CameraAvailability;
 switch (cameras) {
  case Available: return "cameras not connected";
  case NotStarted: return "cameras not started";
  case Disabled: return "cameras disabled in SteamVR's settings";
  case StandaloneInstalled: return "cameras unavailable: standalone QuestLHSync or LHSync is installed";
  case OtherDriverLoaded: return "cameras unavailable: another alignment driver is loaded";
  case CheckFailed: return "cameras unavailable: couldn't check for other camera drivers";
  case StartFailed: return "cameras unavailable: they couldn't start";
  case RestartRequired: return "cameras unavailable until SteamVR restarts: the headset changed";
  case WiredHeadset: return "cameras unavailable: wired headset";
  case UnsupportedHeadset: return "cameras unavailable: unsupported headset";
 }
 return "unknown";
}
// For the log only. The cameras are asked again here, so they may have moved on since the owner was decided.
const char* DriverHost::OwnerReason(alignment::Owner owner) const {
 if (owner == alignment::Owner::External)
  return alignment::Current().status.reason == alignment::Reason::UpstreamSpaceSync ? "SpaceSync is loaded" : "standalone QuestLHSync or LHSync is loaded";
 if (headsetIdentity.pending) return "waiting for this headset's profile";
 if (owner == alignment::Owner::Lighthouse && method == alignment::Method::Lighthouse) return "selected";
 const auto cameras = qlhs::State();
 if (cameras.holding) return "cameras have an alignment";
 if (cameras.hiding) return "cameras connected, no alignment yet";
 if (cameras.connecting) return "cameras connecting";
 return CamerasNotUsed(cameras.availability);
}
void DriverHost::SetAlignmentPolicy(const protocol::AlignmentPolicy& policy) {
 std::lock_guard<std::recursive_mutex> guard(alignmentMutex);
 ObserveHeadset();
 // Any NUL ends the serial: debug builds of strncpy_s fill the rest of the buffer with 0xFE.
 if (!std::memchr(policy.serial, 0, sizeof policy.serial) || !headsetIdentity.Accepts(policy.serial)) return;
 if ((unsigned)policy.method > 2) return;
 alignment::SetMethod(policy.method);
 // The overlay sends it again and again.
 if (!methodKnown || policy.method != method) LOG("Alignment method: %s", MethodName(policy.method));
 method = policy.method;
 methodKnown = true;
 headsetIdentity.pending = false;
 alignment::SetProfilePending(false);
}

void DriverHost::GetStatus(protocol::DriverStatus& status)
{
 std::lock_guard<std::recursive_mutex> guard(alignmentMutex);
 const auto now = alignment::Current();
 UpdatePoseOwner(now.owner); // or it would report the new owner along with the alignment of the old one
 status.state = now.status.state;
 status.reason = now.status.reason;
 status.cameras = now.status.cameras;
 lighthouse.GetStatus(status);
}

void DriverHost::UpdatePoseOwner(alignment::Owner owner)
{
 bool changedHeadset = headsetResetPending; headsetResetPending = false;
 // Identity changes reset state even when Lighthouse stays the alignment owner.
 if (owner != poseOwner || changedHeadset) lighthouse.OwnershipChanged(owner == alignment::Owner::Lighthouse, changedHeadset);
 if (!poseOwnerLogged) LOG("Pose owner: %s (%s)", OwnerName(owner), OwnerReason(owner));
 else if (owner != poseOwner) LOG("Pose owner: %s -> %s (%s)", OwnerName(poseOwner), OwnerName(owner), OwnerReason(owner));
 poseOwnerLogged = true;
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
 if (owner != alignment::Owner::External) {
  if (headsetIdentity.pending) qlhs::ObserveStation(id, pose);
  else owner = qlhs::Pose(id, pose);
 }
 UpdatePoseOwner(owner);
 if (owner == alignment::Owner::Lighthouse) lighthouse.HandleDevicePoseUpdated(id, pose);
}
