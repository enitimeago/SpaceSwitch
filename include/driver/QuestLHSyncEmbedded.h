// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include "AlignmentOwnership.h"
#include <openvr_driver.h>
namespace qlhs {
enum class InitReason { Running, Disabled, Installed, Loaded, Unreadable, Stopped };
struct PoseResult { alignment::Owner owner; bool modified; bool forwarded; };
void SetMethod(alignment::Method);
void SetProfilePending(bool);
alignment::Method SelectedMethod();
void HeadsetChanged();
bool RestartRequired();
alignment::Owner CurrentOwner();
void Init(vr::IVRDriverContext*);
void Cleanup();
void RunFrame();
PoseResult Pose(uint32_t, vr::DriverPose_t&);
InitReason Reason();
// Internal bridge implemented by the upstream glue's QLHS_EMBEDDED blocks.
void EngineInit(vr::IVRDriverContext*);
void EngineCleanup();
void EngineRunFrame();
alignment::Inputs EngineState();
PoseResult EnginePose(uint32_t, vr::DriverPose_t&);
void EngineEnabled(bool);
// Whether the engine has already classified SteamVR's headset (bound to it, found it wired, or rejected it).
bool EngineSawHeadset();
// Loader-safe: atomic stores only; caller holds externalFence.
void EngineStopEffects() noexcept;
// Whether, and why, another driver owns alignment this session (latched). Upstream SpaceSync wins over a
// standalone QuestLHSync: two drivers rewriting the same poses would fight, so SpaceSwitch yields entirely.
alignment::Yield CurrentYield();
bool ExternalLoaded();
}
