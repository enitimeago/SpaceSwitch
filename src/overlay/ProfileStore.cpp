// SPDX-License-Identifier: AGPL-3.0-only
// Modified by Shinyflvres, 2026-08-23. Part of SpaceSync, a modified version of OpenVR-SpaceOverride by Nyabsi (AGPL-3.0). See NOTICE.md

#include "ProfileStore.h"
#include "Brand.h"

#include <algorithm>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

static picojson::array FloatArray(const float *buf, int numFloats)
{
	picojson::array arr;

	for (int i = 0; i < numFloats; i++)
		arr.push_back(picojson::value(double(buf[i])));

	return arr;
}

static void LoadFloatArray(const picojson::value &obj, float *buf, int numFloats)
{
	if (!obj.is<picojson::array>())
		throw std::runtime_error("expected array, got " + obj.to_str());

	auto &arr = obj.get<picojson::array>();
	if (arr.size() != numFloats)
		throw std::runtime_error("wrong buffer size");

	for (int i = 0; i < numFloats; i++)
		buf[i] = (float) arr[i].get<double>();
}

// Settings every headset shares, read from (and written into) each saved entry.
static void ParseShared(CalibrationContext &ctx, picojson::object obj)
{
	if (obj["dynPower"].is<bool>())
		ctx.dynamicBasestationPower = obj["dynPower"].get<bool>();
	else
		ctx.dynamicBasestationPower = false;

	ctx.dynamicPowerMode = obj["dynPowerMode"].is<double>() && obj["dynPowerMode"].get<double>() == 1.0 ? 1 : 0;

	if (obj["bsManagement"].is<bool>())
		ctx.basestationManagement = obj["bsManagement"].get<bool>();
	else
		ctx.basestationManagement = true;

	if (obj["allowSameSpaceCal"].is<bool>())
		ctx.allowSameSpaceCalibration = obj["allowSameSpaceCal"].get<bool>();
	else
		ctx.allowSameSpaceCalibration = false;

	if (obj["lockBaseStations"].is<bool>())
		ctx.lockBaseStations = obj["lockBaseStations"].get<bool>();
	else
		ctx.lockBaseStations = false;

	if (obj["disableVoice"].is<bool>())
		ctx.disableVoiceHelp = obj["disableVoice"].get<bool>();
	else
		ctx.disableVoiceHelp = false;

	if (obj["language"].is<double>())
		ctx.language = (int)obj["language"].get<double>();
	else
		ctx.language = 0;
	if (ctx.language < 0 || ctx.language > 3)
		ctx.language = 0;

	if (obj["uiScale"].is<double>())
		ctx.uiScale = (float)obj["uiScale"].get<double>();
	else
		ctx.uiScale = 1.25f;
	if (ctx.uiScale < 0.8f) ctx.uiScale = 0.8f;
	if (ctx.uiScale > 2.0f) ctx.uiScale = 2.0f;

	if (obj["calibration_speed"].is<double>())
		ctx.calibrationSpeed = (CalibrationContext::Speed)(int) obj["calibration_speed"].get<double>();
}

static void WriteShared(const CalibrationContext &ctx, picojson::object &profile)
{
	profile["dynPower"].set<bool>(ctx.dynamicBasestationPower);
	double dynPowerMode = (double)ctx.dynamicPowerMode;
	profile["dynPowerMode"].set<double>(dynPowerMode);
	profile["bsManagement"].set<bool>(ctx.basestationManagement);
	profile["allowSameSpaceCal"].set<bool>(ctx.allowSameSpaceCalibration);
	profile["lockBaseStations"].set<bool>(ctx.lockBaseStations);
	profile["disableVoice"].set<bool>(ctx.disableVoiceHelp);
	double language = (double)ctx.language;
	profile["language"].set<double>(language);
	double uiScale = ctx.uiScale;
	profile["uiScale"].set<double>(uiScale);
	double speed = (int) ctx.calibrationSpeed;
	profile["calibration_speed"].set<double>(speed);
}

static std::string EntryString(const picojson::object &obj, const char *key)
{
	auto it = obj.find(key);
	return it != obj.end() && it->second.is<std::string>() ? it->second.get<std::string>() : std::string();
}

// A settings-only entry holds the shared settings while no headset has a calibration.
static bool IsSettingsOnly(const picojson::object &obj)
{
	auto it = obj.find("settings_only");
	return it != obj.end() && it->second.is<bool>() && it->second.get<bool>();
}

// The per-headset part: the calibration and the settings that go with it.
static void ParseHeadset(CalibrationContext &ctx, picojson::object obj)
{
	ctx.validProfile = false;
	ctx.targetTrackingSystem = obj["target_tracking_system"].get<std::string>();

	ctx.alignmentMethod = protocol::AlignmentMethod::Automatic;
 if (obj["alignmentMethod"].is<double>()) {
  int m = (int)obj["alignmentMethod"].get<double>();
  if (m >= 0 && m <= 2) ctx.alignmentMethod = static_cast<protocol::AlignmentMethod>(m);
 }
 ctx.hmdSerial = EntryString(obj, "hmd_serial");
	ctx.hmdModel = EntryString(obj, "hmd_model");
 if (obj["alignment_only"].is<bool>() && obj["alignment_only"].get<bool>()) {
  auto method = ctx.alignmentMethod;
  auto serial = ctx.hmdSerial, model = ctx.hmdModel;
  ctx.Clear(); ctx.alignmentMethod = method; ctx.hmdSerial = serial; ctx.hmdModel = model;
  ctx.hmdSystem = EntryString(obj, "hmd_system"); return;
 }
	ctx.hmdSystem = EntryString(obj, "hmd_system");
	if (obj["tracker_serial"].is<std::string>())
		ctx.trackerSerial = obj["tracker_serial"].get<std::string>();
	ctx.calibratedRotation(0) = obj["roll"].get<double>();
	ctx.calibratedRotation(1) = obj["yaw"].get<double>();
	ctx.calibratedRotation(2) = obj["pitch"].get<double>();
	ctx.calibratedTranslation(0) = obj["x"].get<double>();
	ctx.calibratedTranslation(1) = obj["y"].get<double>();
	ctx.calibratedTranslation(2) = obj["z"].get<double>();

	if (obj["scale"].is<double>())
		ctx.calibratedScale = obj["scale"].get<double>();
	else
		ctx.calibratedScale = 1.0;

	if (obj["targetModelScale"].is<double>())
		ctx.targetModelScale = obj["targetModelScale"].get<double>();
	else
		ctx.targetModelScale = ctx.calibratedScale;

	if (obj["hmdScale"].is<double>())
		ctx.hmdScale = obj["hmdScale"].get<double>();
	else
		ctx.hmdScale = 1.0;

	if (ctx.targetModelScale <= 0.0)
		ctx.targetModelScale = 1.0;
	if (ctx.hmdScale <= 0.0)
		ctx.hmdScale = 1.0;

	ctx.calibrationLatencyValid = obj["calLatencyRot"].is<double>() && obj["calLatencyPos"].is<double>();
	ctx.calibrationLatencyRot = ctx.calibrationLatencyValid ? obj["calLatencyRot"].get<double>() : 0.0;
	ctx.calibrationLatencyPos = ctx.calibrationLatencyValid ? obj["calLatencyPos"].get<double>() : 0.0;

	ctx.calibrationSpotValid = obj["calSpotX"].is<double>() && obj["calSpotY"].is<double>() && obj["calSpotZ"].is<double>();
	ctx.calibrationSpot = ctx.calibrationSpotValid
		? Eigen::Vector3d(obj["calSpotX"].get<double>(), obj["calSpotY"].get<double>(), obj["calSpotZ"].get<double>())
		: Eigen::Vector3d::Zero();

	ctx.fallbackToSlam = obj["fallbackSlam"].get<bool>();
	ctx.enableAngularVelocity = obj["eAngVel"].get<bool>();

	if (obj["continuousSync"].is<bool>())
		ctx.continuousSync = obj["continuousSync"].get<bool>();
	else
		ctx.continuousSync = true;

	if (obj["followSlam"].is<bool>())
		ctx.followSlamHmd = obj["followSlam"].get<bool>();
	else
		ctx.followSlamHmd = false;

	if (obj["noHeadTracker"].is<bool>())
		ctx.noHeadTracker = obj["noHeadTracker"].get<bool>();
	else
		ctx.noHeadTracker = false;

	if (obj["calibratedNoTracker"].is<bool>())
		ctx.calibratedNoTracker = obj["calibratedNoTracker"].get<bool>();
	else
		ctx.calibratedNoTracker = ctx.noHeadTracker;

	if (obj["mountRefined"].is<bool>())
		ctx.mountRefined = obj["mountRefined"].get<bool>();
	else
		ctx.mountRefined = false;

	if (obj["lhSmoothing"].is<double>())
	{
		ctx.lighthouseSmoothing = obj["lhSmoothing"].get<double>();
		if (ctx.lighthouseSmoothing < 0.0) ctx.lighthouseSmoothing = 0.0;
		if (ctx.lighthouseSmoothing > 100.0) ctx.lighthouseSmoothing = 100.0;
	}
	else
		ctx.lighthouseSmoothing = 0.0;

	if (obj["latencyComp"].is<double>())
	{
		ctx.latencyCompensation = obj["latencyComp"].get<double>();
		if (ctx.latencyCompensation < 0.0) ctx.latencyCompensation = 0.0;
		if (ctx.latencyCompensation > 100.0) ctx.latencyCompensation = 100.0;
	}
	else
		ctx.latencyCompensation = 40.0;

	if (obj["hideHeadTracker"].is<bool>())
		ctx.hideHeadTracker = obj["hideHeadTracker"].get<bool>();
	else
		ctx.hideHeadTracker = false;

	if (obj["stayAligned"].is<bool>())
		ctx.stayAligned = obj["stayAligned"].get<bool>();
	else
		ctx.stayAligned = false;

	if (obj["predictionTime"].is<double>())
		ctx.predictionTime = obj["predictionTime"].get<double>();
	else
		ctx.predictionTime = 1.0;

	auto loadOneEuro = [&](const char *key, protocol::OneEuroParams &out, protocol::OneEuroParams def) {
		out = def;
		if (!obj[key].is<picojson::object>())
			return;
		auto o = obj[key].get<picojson::object>();
		if (o["minCutoff"].is<double>()) out.minCutoff = o["minCutoff"].get<double>();
		if (o["beta"].is<double>())      out.beta = o["beta"].get<double>();
		if (o["dCutoff"].is<double>())   out.dCutoff = o["dCutoff"].get<double>();
	};

	ctx.headFilterEnabled = obj["headFilterEnabled"].is<bool>() ? obj["headFilterEnabled"].get<bool>() : true;
	loadOneEuro("headFilter", ctx.headFilterParams, { 2.0, 0.5, 1.0 });
	loadOneEuro("driftFilter", ctx.driftFilterParams, { 1.0, 0.4, 0.85 });

	if (obj["rel_qw"].is<double>())
	{
		ctx.relativeRotation.w = obj["rel_qw"].get<double>();
		ctx.relativeRotation.x = obj["rel_qx"].get<double>();
		ctx.relativeRotation.y = obj["rel_qy"].get<double>();
		ctx.relativeRotation.z = obj["rel_qz"].get<double>();
		ctx.relativeTranslation.v[0] = obj["rel_tx"].get<double>();
		ctx.relativeTranslation.v[1] = obj["rel_ty"].get<double>();
		ctx.relativeTranslation.v[2] = obj["rel_tz"].get<double>();
		ctx.validRelativeOffset = true;
	}
	else
	{
		ctx.validRelativeOffset = false;
	}

	ctx.tiltHistory.clear();
	if (obj["tiltHistory"].is<picojson::array>())
	{
		for (auto &entry : obj["tiltHistory"].get<picojson::array>())
		{
			if (!entry.is<picojson::array>())
				continue;
			auto &v = entry.get<picojson::array>();
			if (v.size() != 3 || !v[0].is<double>() || !v[1].is<double>() || !v[2].is<double>())
				continue;
			Eigen::Vector3d g(v[0].get<double>(), v[1].get<double>(), v[2].get<double>());
			if (g.norm() > 0.5)
				ctx.tiltHistory.push_back(g.normalized());
		}
	}
	ctx.tiltFingerprint = obj["tiltFingerprint"].is<std::string>() ? obj["tiltFingerprint"].get<std::string>() : std::string();
	ctx.tiltSessionEntry = -1;
	ctx.tiltStepsRecorded = 0;

	// Another headset's chaperone must not carry over.
	ctx.chaperone.valid = false;
	ctx.chaperone.autoApply = true;
	ctx.chaperone.geometry.clear();

	// Upstream SpaceSync saves an uncalibrated entry with validProfile=false (and no headset
	// serial); without the flag it would pass for a calibration. Entries predating it are valid.
	bool savedValidProfile = obj["validProfile"].is<bool>() ? obj["validProfile"].get<bool>() : true;

	if (obj["chaperone"].is<picojson::object>())
	{
		auto chaperone = obj["chaperone"].get<picojson::object>();
		ctx.chaperone.autoApply = chaperone["auto_apply"].get<bool>();

		LoadFloatArray(chaperone["play_space_size"], ctx.chaperone.playSpaceSize.v, 2);

		LoadFloatArray(
			chaperone["standing_center"],
			(float *) ctx.chaperone.standingCenter.m,
			sizeof(ctx.chaperone.standingCenter.m) / sizeof(float)
		);

		if (!chaperone["geometry"].is<picojson::array>())
			throw std::runtime_error("chaperone geometry is not an array");

		auto &geometry = chaperone["geometry"].get<picojson::array>();

		if (geometry.size() > 0)
		{
			ctx.chaperone.geometry.resize(geometry.size() * sizeof(float) / sizeof(ctx.chaperone.geometry[0]));
			LoadFloatArray(chaperone["geometry"], (float *) ctx.chaperone.geometry.data(), geometry.size());

			ctx.chaperone.valid = true;
		}
	}

	ctx.validProfile = savedValidProfile;
}

static picojson::object WriteHeadset(CalibrationContext &ctx)
{
	picojson::object profile;
	profile["validProfile"].set<bool>(ctx.validProfile);
	profile["target_tracking_system"].set<std::string>(ctx.targetTrackingSystem);
	double method = (int)ctx.alignmentMethod;
 profile["alignmentMethod"].set<double>(method);
	profile["hmd_serial"].set<std::string>(ctx.hmdSerial);
	profile["hmd_model"].set<std::string>(ctx.hmdModel);
	profile["hmd_system"].set<std::string>(ctx.hmdSystem);
	profile["tracker_serial"].set<std::string>(ctx.trackerSerial);
	profile["roll"].set<double>(ctx.calibratedRotation(0));
	profile["yaw"].set<double>(ctx.calibratedRotation(1));
	profile["pitch"].set<double>(ctx.calibratedRotation(2));
	profile["x"].set<double>(ctx.calibratedTranslation(0));
	profile["y"].set<double>(ctx.calibratedTranslation(1));
	profile["z"].set<double>(ctx.calibratedTranslation(2));
	profile["scale"].set<double>(ctx.calibratedScale);
	profile["targetModelScale"].set<double>(ctx.targetModelScale);
	profile["hmdScale"].set<double>(ctx.hmdScale);
	if (ctx.calibrationLatencyValid)
	{
		profile["calLatencyRot"].set<double>(ctx.calibrationLatencyRot);
		profile["calLatencyPos"].set<double>(ctx.calibrationLatencyPos);
	}
	if (ctx.calibrationSpotValid)
	{
		profile["calSpotX"].set<double>(ctx.calibrationSpot.x());
		profile["calSpotY"].set<double>(ctx.calibrationSpot.y());
		profile["calSpotZ"].set<double>(ctx.calibrationSpot.z());
	}
	profile["calibratedNoTracker"].set<bool>(ctx.calibratedNoTracker);

	profile["fallbackSlam"].set<bool>(ctx.fallbackToSlam);
	profile["eAngVel"].set<bool>(ctx.enableAngularVelocity);
	profile["continuousSync"].set<bool>(ctx.continuousSync);
	profile["followSlam"].set<bool>(ctx.followSlamHmd);
	profile["noHeadTracker"].set<bool>(ctx.noHeadTracker);
	profile["mountRefined"].set<bool>(ctx.mountRefined);
	double lhSmoothing = ctx.lighthouseSmoothing;
	profile["lhSmoothing"].set<double>(lhSmoothing);
	double latencyComp = ctx.latencyCompensation;
	profile["latencyComp"].set<double>(latencyComp);
	profile["hideHeadTracker"].set<bool>(ctx.hideHeadTracker);
	profile["stayAligned"].set<bool>(ctx.stayAligned);

	double time = ctx.predictionTime;
	profile["predictionTime"].set<double>(time);

	profile["headFilterEnabled"].set<bool>(ctx.headFilterEnabled);

	auto saveOneEuro = [](const protocol::OneEuroParams &p) {
		picojson::object o;
		o["minCutoff"].set<double>(p.minCutoff);
		o["beta"].set<double>(p.beta);
		o["dCutoff"].set<double>(p.dCutoff);
		return o;
	};
	profile["headFilter"].set<picojson::object>(saveOneEuro(ctx.headFilterParams));
	profile["driftFilter"].set<picojson::object>(saveOneEuro(ctx.driftFilterParams));

	if (ctx.validRelativeOffset)
	{
		profile["rel_qw"].set<double>(ctx.relativeRotation.w);
		profile["rel_qx"].set<double>(ctx.relativeRotation.x);
		profile["rel_qy"].set<double>(ctx.relativeRotation.y);
		profile["rel_qz"].set<double>(ctx.relativeRotation.z);
		profile["rel_tx"].set<double>(ctx.relativeTranslation.v[0]);
		profile["rel_ty"].set<double>(ctx.relativeTranslation.v[1]);
		profile["rel_tz"].set<double>(ctx.relativeTranslation.v[2]);
	}

	picojson::array tiltHistory;
	for (auto &g : ctx.tiltHistory)
	{
		picojson::array v;
		v.push_back(picojson::value(g.x()));
		v.push_back(picojson::value(g.y()));
		v.push_back(picojson::value(g.z()));
		tiltHistory.push_back(picojson::value(v));
	}
	profile["tiltHistory"].set<picojson::array>(tiltHistory);
	profile["tiltFingerprint"].set<std::string>(ctx.tiltFingerprint);

	if (ctx.chaperone.valid)
	{
		picojson::object chaperone;
		chaperone["auto_apply"].set<bool>(ctx.chaperone.autoApply);
		chaperone["play_space_size"].set<picojson::array>(FloatArray(ctx.chaperone.playSpaceSize.v, 2));

		chaperone["standing_center"].set<picojson::array>(FloatArray(
			(float *) ctx.chaperone.standingCenter.m,
			sizeof(ctx.chaperone.standingCenter.m) / sizeof(float)
		));

		chaperone["geometry"].set<picojson::array>(FloatArray(
			(float *) ctx.chaperone.geometry.data(),
			sizeof(ctx.chaperone.geometry[0]) / sizeof(float) * ctx.chaperone.geometry.size()
		));

		profile["chaperone"].set<picojson::object>(chaperone);
	}

	return profile;
}

static const char *RegistryKey = BRAND_SETTINGS_KEY;
// Until SpaceSwitch has saved once, upstream SpaceSync's profiles (and before those, OpenVR-SpaceOverride's)
// are imported so nobody has to recalibrate. They are only ever read: switching back to upstream finds its
// settings exactly as it left them, and a newer upstream can change its format without affecting ours.
static const char *ImportRegistryKeys[] = { UPSTREAM_SETTINGS_KEY, LEGACY_SETTINGS_KEY };

ProfileStore::ProfileStore(ReadValue read, WriteValue write)
	: read(std::move(read)), write(std::move(write))
{
}

std::string ProfileStore::ReadConfig()
{
	std::string str = read(RegistryKey);
	for (const char *key : ImportRegistryKeys)
	{
		if (!str.empty())
			break;
		str = read(key);
		if (!str.empty())
			std::cerr << "Importing profiles from HKCU Local Settings\\" << key << " (read only)" << std::endl;
	}
	return str;
}

void ProfileStore::ReadEntries()
{
	entriesRead = true;
	entries.clear();
	readFailed = backUpFirst = true;   // until it is through
	loadedTooLate = false;
	bool skipped = false;

	auto str = ReadConfig();
	if (!str.empty())
	{
		picojson::value v;
		std::string err;
		auto end = picojson::parse(v, str.cbegin(), str.cend(), &err);
		if (!err.empty())
			throw std::runtime_error(err);
		if (!v.is<picojson::array>())
			throw std::runtime_error("profiles are not an array");
		for (auto &entry : v.get<picojson::array>())
			if (entry.is<picojson::object>())
				entries.push_back(entry.get<picojson::object>());
			else
				skipped = true;
		// picojson stops at the end of the array, whatever follows.
		if (std::any_of(end, str.cend(), [](char c) { return c != ' ' && c != '\t' && c != '\r' && c != '\n' && c != '\0'; }))
			skipped = true;
	}
	readFailed = false;
	backUpFirst = skipped;
}

void ProfileStore::EnsureEntriesRead()
{
	if (entriesRead)
		return;
	try
	{
		ReadEntries();
	}
	catch (const std::runtime_error &e)
	{
		std::cerr << "Error reading profiles: " << e.what() << std::endl;
	}
}

// Copies the stored value, exactly as it is, to the first free "Unreadable <n>" subkey.
bool ProfileStore::BackUpStored()
{
	try
	{
		std::string stored = read(RegistryKey);
		if (stored.empty())
			return true;
		for (int n = 1;; ++n)
		{
			std::string key = std::string(RegistryKey) + "\\Unreadable " + std::to_string(n);
			std::string existing = read(key.c_str());
			if (existing == stored)
				return true;
			if (!existing.empty())
				continue;
			if (!write(key.c_str(), stored))
				return false;
			std::cerr << "Profiles that didn't load copied to HKCU Local Settings\\" << key << std::endl;
			return true;
		}
	}
	catch (const std::runtime_error &e)
	{
		std::cerr << "Error backing up profiles: " << e.what() << std::endl;
		return false;
	}
}

// The entry of a headset (the most recent one if the headset is unknown). One saved before profiles
// were bound to a headset stands in for any headset, which then binds it.
static int FindEntry(const std::vector<picojson::object> &entries, const std::string &serial)
{
	int legacy = -1;
	for (size_t i = 0; i < entries.size(); ++i)
	{
		if (IsSettingsOnly(entries[i]))
			continue;
		std::string entrySerial = EntryString(entries[i], "hmd_serial");
		if (serial.empty() || entrySerial == serial)
			return (int)i;
		if (entrySerial.empty() && legacy < 0)
			legacy = (int)i;
	}
	return legacy;
}

ProfileLoad ProfileStore::Load(CalibrationContext &ctx)
{
	ctx.validProfile = false;

	try
	{
		ReadEntries();
	}
	catch (const std::runtime_error &e)
	{
		std::cerr << "Error loading profile: " << e.what() << std::endl;
		return ProfileLoad::Unreadable;
	}

	if (entries.empty())
	{
		std::cout << "Profile is empty" << std::endl;
		ctx.Clear();
		return ProfileLoad::Empty;
	}

	try
	{
		ParseShared(ctx, entries[0]);

		int index = FindEntry(entries, ctx.activeHeadset);
		if (index < 0)
		{
			// No calibration for this headset: the per-headset settings of the last one carry over.
			bool continuousSync = ctx.continuousSync;
			ctx.Clear();
			ctx.continuousSync = continuousSync;
			std::cout << "No profile for headset " << ctx.activeHeadset << std::endl;
			return ProfileLoad::NoHeadsetProfile;
		}

		ParseHeadset(ctx, entries[index]);
		std::cout << "Loaded profile" << (ctx.hmdSerial.empty() ? std::string() : " of headset " + ctx.hmdSerial) << std::endl;
		return ProfileLoad::Loaded;
	}
	catch (const std::runtime_error &e)
	{
		std::cerr << "Error loading profile: " << e.what() << std::endl;
		backUpFirst = true;
		return ProfileLoad::HeadsetUnreadable;
	}
}

void ProfileStore::Save(CalibrationContext &ctx)
{
	std::cout << "Saving profile to registry" << std::endl;
	if (readFailed)
	{
		// It may be readable by now.
		entriesRead = false;
		EnsureEntriesRead();
		loadedTooLate = !readFailed && !entries.empty();
	}
	EnsureEntriesRead();
	// Without a calibration of its own, ctx has nothing better than what is stored. Only Remove changes that.
	const bool keepStored = loadedTooLate && !ctx.validProfile;

	// Entries only change once they are stored.
	auto next = entries;
	if (!keepStored && (ctx.validProfile || !ctx.activeHeadset.empty()))
	{
		if (!ctx.validProfile) ctx.hmdSerial = ctx.activeHeadset;
		// Replaces this headset's entry, and an unbound one from before profiles were per headset.
		next.erase(std::remove_if(next.begin(), next.end(), [&](const picojson::object &entry) {
			std::string serial = EntryString(entry, "hmd_serial");
			return IsSettingsOnly(entry) || serial == ctx.hmdSerial || serial.empty();
		}), next.end());
		picojson::object entry;
		try
		{
			entry = WriteHeadset(ctx);
		}
		catch (const std::runtime_error &e)
		{
			// picojson refuses NaN and infinity in arrays (chaperone, tilt history), but not in plain values.
			std::cerr << "Profile not saved, it holds a value that can't be stored " << e.what() << std::endl;
			return;
		}
  entry["alignment_only"] = picojson::value(!ctx.validProfile);
  next.insert(next.begin(), entry);
	}

	if (next.empty())
	{
		picojson::object settings;
		settings["settings_only"] = picojson::value(true);
		next.push_back(settings);
	}
	if (!keepStored)
		for (auto &entry : next)
			WriteShared(ctx, entry);

	picojson::array profiles;
	for (auto &entry : next)
		profiles.push_back(picojson::value(entry));
	std::string str = picojson::value(profiles).serialize(true);

	picojson::value readBack;
	std::string err = picojson::parse(readBack, str);
	if (!err.empty())
	{
		std::cerr << "Profile not saved, it couldn't be read back: " << err << std::endl;
		return;
	}
	if ((backUpFirst || (loadedTooLate && !keepStored)) && !BackUpStored())
	{
		std::cerr << "Profile not saved, to keep the stored profiles that didn't load" << std::endl;
		return;
	}
	if (!write(RegistryKey, str))
		return;
	entries = std::move(next);
	readFailed = backUpFirst = false;
	loadedTooLate = keepStored;
}

std::vector<HeadsetProfileInfo> ProfileStore::List()
{
	EnsureEntriesRead();
	std::vector<HeadsetProfileInfo> profiles;
	for (auto &entry : entries)
	{
		if (IsSettingsOnly(entry))
			continue;
		profiles.push_back({ EntryString(entry, "hmd_serial"), EntryString(entry, "hmd_model"), EntryString(entry, "hmd_system") });
	}
	return profiles;
}

bool ProfileStore::LoadOfHeadset(CalibrationContext &ctx, const std::string &serial)
{
	EnsureEntriesRead();
	for (auto &entry : entries)
	{
		if (IsSettingsOnly(entry) || EntryString(entry, "hmd_serial") != serial)
			continue;
		try
		{
			// Parsed aside so a broken entry leaves ctx as it was.
			CalibrationContext loaded = ctx;
			ParseHeadset(loaded, entry);
			ctx = loaded;
			return true;
		}
		catch (const std::runtime_error &e)
		{
			std::cerr << "Error loading the profile of headset " << serial << ": " << e.what() << std::endl;
			return false;
		}
	}
	return false;
}

void ProfileStore::Remove(const std::string &serial)
{
	EnsureEntriesRead();
	entries.erase(std::remove_if(entries.begin(), entries.end(), [&](const picojson::object &entry) {
		return !IsSettingsOnly(entry) && EntryString(entry, "hmd_serial") == serial;
	}), entries.end());
}
