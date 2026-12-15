// SPDX-License-Identifier: AGPL-3.0-only
// Modified by Shinyflvres, 2026-08-23. Part of SpaceSync, a modified version of OpenVR-SpaceOverride by Nyabsi (AGPL-3.0). See NOTICE.md

#pragma once

#include <cstddef>
#include <cstdint>

#ifndef _OPENVR_API
#include <openvr_driver.h>
#endif

#include "Brand.h"

#define SPACESYNC_PIPE_NAME BRAND_PIPE_NAME

namespace protocol
{
	const uint32_t Version = 21; // 21: SpaceSwitch, DriverStatus.yieldReason

	enum class AlignmentMethod { Automatic, Cameras, SpaceSync };
	enum class AlignmentOwner { Nobody, SpaceSync, Camera, External };
	// Mirrors alignment::Yield: why alignmentOwner is External.
	enum class YieldReason { None, StandaloneQuestLHSync, UpstreamSpaceSync };
	struct AlignmentPolicy { AlignmentMethod method; char serial[256]; };
	enum RequestType
	{
		RequestInvalid,
		RequestHandshake,
		RequestSetDeviceTransform,
		RequestSetHmdTracker,
		RequestSetSlamSync,
		RequestSetOneEuro,
		RequestGetStatus,
		RequestSetUniverseLock,
		RequestAlignmentPolicy,
	};

	enum ResponseType
	{
		ResponseInvalid,
		ResponseHandshake,
		ResponseSuccess,
		ResponseStatus,
	};

	struct Protocol
	{
		uint32_t version = Version;
	};

	struct SetDeviceTransform
	{
		uint32_t openVRID;
		bool enabled;
		bool updateTranslation;
		bool updateRotation;
		bool updateScale;
		vr::HmdVector3d_t translation;
		vr::HmdQuaternion_t rotation;
		double scale;

		SetDeviceTransform(uint32_t id, bool enabled) :
			openVRID(id), enabled(enabled), updateTranslation(false), updateRotation(false), updateScale(false) { }

		SetDeviceTransform(uint32_t id, bool enabled, vr::HmdVector3d_t translation) :
			openVRID(id), enabled(enabled), updateTranslation(true), updateRotation(false), updateScale(false), translation(translation) { }

		SetDeviceTransform(uint32_t id, bool enabled, vr::HmdQuaternion_t rotation) :
			openVRID(id), enabled(enabled), updateTranslation(false), updateRotation(true), updateScale(false), rotation(rotation) { }

		SetDeviceTransform(uint32_t id, bool enabled, double scale) :
			openVRID(id), enabled(enabled), updateTranslation(false), updateRotation(false), updateScale(true), scale(scale) { }

		SetDeviceTransform(uint32_t id, bool enabled, vr::HmdVector3d_t translation, vr::HmdQuaternion_t rotation) :
			openVRID(id), enabled(enabled), updateTranslation(true), updateRotation(true), updateScale(false), translation(translation), rotation(rotation) { }

		SetDeviceTransform(uint32_t id, bool enabled, vr::HmdVector3d_t translation, vr::HmdQuaternion_t rotation, double scale) :
			openVRID(id), enabled(enabled), updateTranslation(true), updateRotation(true), updateScale(true), translation(translation), rotation(rotation), scale(scale) { }
	};

	struct SetHmdTracker
	{
		uint32_t hmdID;
		uint32_t trackerID;
		bool enabled;
		bool slamFallback;
		bool enableAngularVelocity;
		float predictionTime;
		vr::HmdQuaternion_t offsetRotation;
		vr::HmdVector3d_t offsetTranslation;
		vr::HmdQuaternion_t calibrationRotation;
		vr::HmdVector3d_t calibrationTranslation;
		double calibrationScale;
		// Headset tracking space scale relative to the head tracker's lighthouse space.
		double hmdScale;
		// Follow SLAM HMD: headset keeps its SLAM pose, lighthouse devices (incl. head tracker) follow it.
		bool followSlamHmd;
		// Follow mode only.
		bool hideHeadTracker;
		bool tiltSeedValid;
		vr::HmdVector3d_t tiltSeed;
		bool stayAligned;
		uint32_t stayHipID;
		bool calibrationLatencyValid;
		double calibrationLatencyRot;
		double calibrationLatencyPos;
	};

	struct SetSlamSync
	{
		uint32_t openVRID;
		bool enabled;
	};

	struct OneEuroParams
	{
		double minCutoff;
		double beta;
		double dCutoff;
	};

	struct SetOneEuro
	{
		bool headEnabled;
		OneEuroParams head;
		OneEuroParams drift;
		double deviceSmoothing;
		double latencyCompensation;
	};

	struct SetUniverseLock
	{
		bool enabled;
		bool calibrating;
		uint32_t command;
	};

	struct DriverStatus
	{
		AlignmentOwner alignmentOwner;
		int cameraInitReason;
		bool cameraRestartRequired;
		bool driftValid;
		bool mountShiftSuspected;
		double tiltDeg;
		double translationDeviationM;
		double latencyMs;
		double latencyPosMs;
		uint32_t jumpsCompensated;
		double sigmaYawDeg;
		double sigmaTranslationM;
		double calmSeconds;
		uint32_t refinementSolves;
		uint32_t refinementTranslationSolves;
		bool refinementValid;
		vr::HmdQuaternion_t offsetRotation;
		vr::HmdVector3d_t offsetTranslation;
		double hmdScale;
		bool slamUpValid;
		vr::HmdVector3d_t slamUpInLighthouse;
		uint32_t tiltSteps;
		bool stayActive;
		bool stayHipFound;
		bool stayBodyReady;
		bool stayRescuing;
		uint32_t stayRecenters;
		uint32_t stayHeld;
		uint32_t stayRescues;
		double stayYawDeg;
		double stayShiftM;
		int32_t lockState;
		uint32_t lockBases;
		uint32_t lockHeldJumps;
		double lockLargestHeldM;
		double lockOffsetM;
		double lockOffsetDeg;
		double lockInconsistentM;
		YieldReason yieldReason;
	};

	struct Request
	{
		RequestType type;

		union {
			SetDeviceTransform setDeviceTransform;
			SetHmdTracker setHmdTracker;
			SetSlamSync setSlamSync;
			SetOneEuro setOneEuro;
			SetUniverseLock setUniverseLock;
			AlignmentPolicy alignmentPolicy;
		};

		Request() : type(RequestInvalid) { }
		Request(RequestType type) : type(type) { }
	};

	struct Response
	{
		ResponseType type;

		// alignas(8) keeps the union, and so the version, at offset 8 whatever DriverStatus contains. It changes
		// nothing today (DriverStatus has doubles); it stops a smaller DriverStatus from moving the version.
		union alignas(8) {
			Protocol protocol;
			DriverStatus status;
		};

		Response() : type(ResponseInvalid) { }
		Response(ResponseType type) : type(type) { }
	};

	// Wire contract for the handshake, across every protocol version: the response type at offset 0 and the
	// version at offset 8, so any overlay can read any driver's version and explain a mismatch (IPCClient).
	static_assert(offsetof(Response, type) == 0 && offsetof(Response, protocol) == 8 &&
		offsetof(Protocol, version) == 0 && sizeof(Protocol::version) == 4 && sizeof(ResponseType) == 4,
		"handshake layout must not change between protocol versions");
	// The handshake request is sent as just its type (IPCClient), so the type must stay first and 4 bytes.
	static_assert(offsetof(Request, type) == 0 && sizeof(RequestType) == 4,
		"handshake request layout must not change between protocol versions");

	// The handshake can't see a Request whose layout changed under the same Version, so catch that here. Sizes
	// only: a change that keeps them, such as swapping two fields, needs a Version bump just the same.
	static_assert(sizeof(Request) == 272 && sizeof(Response) == 296,
		"protocol layout changed: bump protocol::Version, then update these sizes");
}