// SPDX-License-Identifier: AGPL-3.0-only

#pragma once

#include "Calibration.h"

#include <string>
#include <vector>

// Profiles are kept per headset (by serial). Settings shared by every headset are stored in each of them,
// the most recently used profile first, which is the one older SpaceSync builds read.

// Shared settings, plus the profile of ctx.activeHeadset (the most recent one while it is unknown).
// A headset without a profile leaves validProfile false and keeps the per-headset settings as they are.
void LoadProfile(CalibrationContext &ctx);
// Shared settings, plus ctx's profile when valid. Invalid (removed) drops ctx.activeHeadset's profile.
void SaveProfile(CalibrationContext &ctx);

struct HeadsetProfileInfo
{
	std::string serial;
	std::string model;
	std::string system;
};

std::vector<HeadsetProfileInfo> ListHeadsetProfiles();
// Loads only the per-headset part of another headset's profile into ctx.
bool LoadProfileOfHeadset(CalibrationContext &ctx, const std::string &serial);
// Takes effect on the next SaveProfile.
void RemoveHeadsetProfile(const std::string &serial);
