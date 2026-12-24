// SPDX-License-Identifier: AGPL-3.0-only
// Modified by Shinyflvres, 2026-08-23. Part of SpaceSync, a modified version of OpenVR-SpaceOverride by Nyabsi (AGPL-3.0). See NOTICE.md

#pragma once

#include "AlignmentArbiter.h"
#include "IPCServer.h"
#include "LighthouseEngine.h"
#include "QuestLHSyncEmbedded.h"
#include "HeadsetIdentity.h"
#include "PoseDelivery.h"

#include <openvr_driver.h>

#include <mutex>

class DriverHost : public vr::IServerTrackedDeviceProvider
{
public:
	////// Start vr::IServerTrackedDeviceProvider functions

	/** initializes the driver. This will be called before any other methods are called. */
	virtual vr::EVRInitError Init(vr::IVRDriverContext *pDriverContext) override;

	/** cleans up the driver right before it is unloaded */
	virtual void Cleanup() override;

	/** Returns the version of the ITrackedDeviceServerDriver interface used by this driver */
	virtual const char * const *GetInterfaceVersions() { return vr::k_InterfaceVersions; }

	/** Allows the driver do to some work in the main loop of the server. */
	virtual void RunFrame() { qlhs::RunFrame(); }

	/** Returns true if the driver wants to block Standby mode. */
	virtual bool ShouldBlockStandbyMode() { return false; }

	/** Called when the system is entering Standby mode. The driver should switch itself into whatever sort of low-power
	* state it has. */
	virtual void EnterStandby() { }

	/** Called when the system is leaving Standby mode. The driver should switch itself back to
	full operation. */
	virtual void LeaveStandby() { }

	////// End vr::IServerTrackedDeviceProvider functions

	DriverHost() : server(this) { }
	// SteamVR calls Cleanup() first. Without it, the pipe thread must still stop before the members it uses
	// go, and lighthouse is declared after server, so destroyed before it.
	~DriverHost() { server.Stop(); }
	void SetDeviceTransform(const protocol::SetDeviceTransform &newTransform);
	void SetHmdTracker(const protocol::SetHmdTracker &cmd);
	void SetSlamSync(const protocol::SetSlamSync &cmd);
	void SetOneEuro(const protocol::SetOneEuro &cmd);
	void SetUniverseLock(const protocol::SetUniverseLock &cmd);
	void GetStatus(protocol::DriverStatus &status);
	void SetAlignmentPolicy(const protocol::AlignmentPolicy &);
	alignment::HeadsetIdentity headsetIdentity;
	bool headsetResetPending = false;
	bool ObserveHeadset();
	template<class Forward>
 void DeliverDevicePose(uint32_t id, const vr::DriverPose_t& pose, Forward forward) {
  alignment::DeliverPose(alignmentMutex, pose,
   [&](vr::DriverPose_t& sample) { RouteDevicePose(id, sample); }, forward);
 }
 void RouteDevicePose(uint32_t openVRID, vr::DriverPose_t &pose);

private:
	// Tells the Lighthouse engine if the poses changed hands or the headset changed, which clears its alignment.
	// Must come before any alignment the overlay sends, or the next pose would clear that too, and before status.
	void UpdatePoseOwner(alignment::Owner owner);
	const char* OwnerReason(alignment::Owner owner) const;

	std::recursive_mutex alignmentMutex;
	bool shuttingDown = false;
	alignment::Owner poseOwner = alignment::Owner::Lighthouse;
	bool poseOwnerLogged = false;
	// As the overlay last sent it, for the log. AlignmentArbiter keeps the one that counts.
	alignment::Method method = alignment::Method::Automatic;
	bool methodKnown = false;

	IPCServer server;
	LighthouseEngine lighthouse;
};
