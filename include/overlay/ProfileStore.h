// SPDX-License-Identifier: AGPL-3.0-only
// Modified by Shinyflvres, 2026-08-23. Part of SpaceSync, a modified version of OpenVR-SpaceOverride by Nyabsi (AGPL-3.0). See NOTICE.md
//
// Saved profiles, kept as JSON in a registry value. The registry itself is behind two functions, so the
// format, the import from upstream and the per-headset bookkeeping run without Windows in tests
// (profile_import_test). Configuration.cpp gives it the real registry.

#pragma once

#include "Calibration.h"

#include <picojson.h>

#include <functional>
#include <string>
#include <vector>

struct HeadsetProfileInfo
{
	std::string serial;
	std::string model;
	std::string system;
};

// What ProfileStore::Load found.
enum class ProfileLoad
{
	Unreadable,         // the stored profiles can't be read or don't parse: only validProfile changes (to false)
	Empty,              // nothing stored: ctx is cleared
	NoHeadsetProfile,   // shared settings read, nothing for ctx.activeHeadset: its calibration is cleared
	Loaded,             // shared settings and the headset's profile read
	HeadsetUnreadable,  // shared settings read, the headset's profile broken partway
};

class ProfileStore
{
public:
	// The Config value under HKCU\Software\Classes\Local Settings\<key>; "" when missing. Throws
	// std::runtime_error when there may be one but it can't be read, so that it isn't taken for missing.
	using ReadValue = std::function<std::string(const char *key)>;
	// False when it wasn't written.
	using WriteValue = std::function<bool(const char *key, const std::string &value)>;

	ProfileStore(ReadValue read, WriteValue write);

	// Configuration.h describes these, as LoadProfile, SaveProfile, ListHeadsetProfiles,
	// LoadProfileOfHeadset and RemoveHeadsetProfile. Load doesn't apply the language setting.
	ProfileLoad Load(CalibrationContext &ctx);
	// Leaves what is stored alone when the new value couldn't be read back (a NaN in ctx, say). Stored
	// profiles that didn't load are first copied to the subkey "Unreadable <n>", or nothing is saved.
	// If they only become readable after Load, they stay as they are until ctx has a calibration to save.
	void Save(CalibrationContext &ctx);
	std::vector<HeadsetProfileInfo> List();
	bool LoadOfHeadset(CalibrationContext &ctx, const std::string &serial);
	void Remove(const std::string &serial);

private:
	std::string ReadConfig();
	void ReadEntries();
	void EnsureEntriesRead();
	bool BackUpStored();

	ReadValue read;
	WriteValue write;
	// Every saved entry, the most recently used headset first.
	std::vector<picojson::object> entries;
	bool entriesRead = false;
	// The last read failed, so entries is empty whatever is stored.
	bool readFailed = false;
	// Something stored didn't make it into entries or ctx, and a save would replace it.
	bool backUpFirst = false;
	// entries were read after Load had failed: ctx knows neither the headset's profile nor the shared settings.
	bool loadedTooLate = false;
};
