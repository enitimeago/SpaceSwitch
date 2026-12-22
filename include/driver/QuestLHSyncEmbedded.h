// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include "AlignmentOwnership.h"
#include <openvr_driver.h>
#include <mutex>
#include <string>
namespace qlhs {
enum class InitReason { Running, Disabled, Installed, Loaded, Unreadable, Stopped };
// What the cameras are doing, for the host to decide who owns the poses (AlignmentArbiter.h). Not available: not
// started, or bound to another headset; the rest is false then.
struct CameraState { bool available = false, connecting = false, hiding = false, holding = false; };
CameraState State();
// Stops the camera effects now, without waiting for a pose or the engine's worker.
void DisableEffects();
// Every observation of device 0. serial: "" when unreadable. changed: HeadsetIdentity saw another serial.
void HeadsetObserved(const std::string& serial, bool changed);
bool RestartRequired();
void Init(vr::IVRDriverContext*);
void Cleanup();
void RunFrame();
// Changes the pose only if cameras own it. Returns the pose's owner.
alignment::Owner Pose(uint32_t, vr::DriverPose_t&);
InitReason Reason();
// Internal bridge implemented by the upstream glue's QLHS_EMBEDDED blocks.
void EngineInit(vr::IVRDriverContext*);
void EngineCleanup();
void EngineRunFrame();
CameraState EngineState();
// Held by the engine's worker for each of its passes, and by the adapter for each pose.
std::recursive_mutex& EngineMutex();
// QuestLHSync's own handling of a pose: feeds the raw sample to its solver, then aligns or hides the device. True if
// it changed the pose. Call it once per pose, holding EngineMutex.
bool EngineApply(uint32_t, vr::DriverPose_t&);
// off: wired headset or shutdown. steady, gravity: the user's settings. Caller holds EngineMutex.
struct EffectSettings { bool off, steady, gravity; };
EffectSettings EngineEffectSettings();
// Loader-safe: atomic stores only; caller holds externalFence.
void EngineSetEffects(bool gravity, bool relations) noexcept;
// Whether the engine has already classified SteamVR's headset (bound to it, found it wired, or rejected it), and
// the serial device 0 had then ("" if unreadable).
bool EngineBoundHeadset(std::string& serial);
// Loader-safe: atomic stores only; caller holds externalFence.
void EngineStopEffects() noexcept;
// Implemented by the adapter, and called by the engine's worker too: turns the camera effects on if asked to and
// cameras own the poses, off otherwise.
void EngineEnabled(bool);
}
