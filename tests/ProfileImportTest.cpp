// SPDX-License-Identifier: AGPL-3.0-only
//
// profile_import_test <tests/profiles>
//
// ProfileStore on a fake registry: which key profiles are read from and written to, the formats of the
// versions SpaceSwitch imports from (tests/profiles), the defaults for keys an older version didn't write,
// and the per-headset bookkeeping on save. Where the current behaviour looks wrong, the test pins it and
// says so ("known, not fixed").

#include "ProfileStore.h"
#include "Brand.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

static int failures = 0;
static void check(bool ok, const std::string &what)
{
	std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
	if (!ok) ++failures;
}
static void equal(const std::string &what, double got, double want)
{
	bool ok = got == want || (std::isnan(got) && std::isnan(want));
	std::printf("%s %-60s got %.17g want %.17g\n", ok ? "ok  " : "FAIL", what.c_str(), got, want);
	if (!ok) ++failures;
}
static void equal(const std::string &what, const std::string &got, const std::string &want)
{
	bool ok = got == want;
	std::printf("%s %-60s got \"%s\" want \"%s\"\n", ok ? "ok  " : "FAIL", what.c_str(), got.c_str(), want.c_str());
	if (!ok) ++failures;
}

static const std::string SpaceSwitchKey = BRAND_SETTINGS_KEY;
static const std::string SpaceSyncKey = UPSTREAM_SETTINGS_KEY;
static const std::string SpaceOverrideKey = LEGACY_SETTINGS_KEY;

// The Config values of HKCU\Software\Classes\Local Settings\<key>, and every write to them.
struct FakeRegistry
{
	std::map<std::string, std::string> values;
	std::vector<std::string> reads;
	std::vector<std::string> writes;
	bool failReads = false;
	std::string failWritesTo;

	ProfileStore Store()
	{
		return ProfileStore(
			[this](const char *key) {
				reads.push_back(key);
				if (failReads) throw std::runtime_error("access denied");
				auto it = values.find(key);
				return it == values.end() ? std::string() : it->second;
			},
			[this](const char *key, const std::string &value) {
				writes.push_back(key);
				if (key == failWritesTo) return false;
				values[key] = value;
				return true;
			});
	}
};

static std::filesystem::path FixtureDir;

static std::string Fixture(const char *name)
{
	std::ifstream in(FixtureDir / name, std::ios::binary);
	if (!in)
	{
		std::printf("FAIL cannot read %s\n", (FixtureDir / name).string().c_str());
		++failures;
		return "";
	}
	std::stringstream s;
	s << in.rdbuf();
	return s.str();
}

static std::vector<picojson::object> Entries(const std::string &config)
{
	picojson::value v;
	std::string err = picojson::parse(v, config);
	std::vector<picojson::object> entries;
	if (!err.empty() || !v.is<picojson::array>())
		return entries;
	for (auto &e : v.get<picojson::array>())
		entries.push_back(e.is<picojson::object>() ? e.get<picojson::object>() : picojson::object());
	return entries;
}

static double Num(const picojson::object &o, const char *key)
{
	auto it = o.find(key);
	return it != o.end() && it->second.is<double>() ? it->second.get<double>() : NAN;
}

static std::string Str(const picojson::object &o, const char *key)
{
	auto it = o.find(key);
	return it != o.end() && it->second.is<std::string>() ? it->second.get<std::string>() : "<missing>";
}

static bool Has(const picojson::object &o, const char *key)
{
	return o.find(key) != o.end();
}

static std::string Serialize(const std::vector<picojson::object> &entries)
{
	picojson::array a;
	for (auto &e : entries)
		a.push_back(picojson::value(e));
	return picojson::value(a).serialize(true);
}

// A context as the overlay has it before loading: defaults, and the connected headset.
static CalibrationContext Context(const std::string &activeHeadset)
{
	CalibrationContext ctx;
	ctx.Clear();
	ctx.activeHeadset = activeHeadset;
	return ctx;
}

// Every per-headset value an entry stores, against what Load put in ctx.
static void MatchesEntry(const std::string &name, const CalibrationContext &ctx, const picojson::object &e)
{
	equal(name + ": target_tracking_system", ctx.targetTrackingSystem, Str(e, "target_tracking_system"));
	equal(name + ": hmd_serial", ctx.hmdSerial, Str(e, "hmd_serial"));
	equal(name + ": tracker_serial", ctx.trackerSerial, Str(e, "tracker_serial"));
	equal(name + ": roll", ctx.calibratedRotation(0), Num(e, "roll"));
	equal(name + ": yaw", ctx.calibratedRotation(1), Num(e, "yaw"));
	equal(name + ": pitch", ctx.calibratedRotation(2), Num(e, "pitch"));
	equal(name + ": x", ctx.calibratedTranslation(0), Num(e, "x"));
	equal(name + ": y", ctx.calibratedTranslation(1), Num(e, "y"));
	equal(name + ": z", ctx.calibratedTranslation(2), Num(e, "z"));
	equal(name + ": scale", ctx.calibratedScale, Num(e, "scale"));
	if (Has(e, "rel_qw"))
	{
		check(ctx.validRelativeOffset, name + ": relative offset valid");
		equal(name + ": rel_qw", ctx.relativeRotation.w, Num(e, "rel_qw"));
		equal(name + ": rel_qz", ctx.relativeRotation.z, Num(e, "rel_qz"));
		equal(name + ": rel_tx", ctx.relativeTranslation.v[0], Num(e, "rel_tx"));
		equal(name + ": rel_tz", ctx.relativeTranslation.v[2], Num(e, "rel_tz"));
	}
	else
		check(!ctx.validRelativeOffset, name + ": no relative offset");
	check(ctx.fallbackToSlam == e.at("fallbackSlam").get<bool>(), name + ": fallbackSlam");
	check(ctx.enableAngularVelocity == e.at("eAngVel").get<bool>(), name + ": eAngVel");
}

static void ImportOrder()
{
	std::printf("\n== which key is read, and that only SpaceSwitch's is written\n");
	std::string fork = Fixture("spacesync-key-fork.json");
	std::string upstream = Fixture("spacesync-ea8fdb1.json");
	std::string override6604 = Fixture("spaceoverride-6604e42.json");

	{
		FakeRegistry reg;
		auto store = reg.Store();
		auto ctx = Context("HMD-SERIAL-1");
		check(store.Load(ctx) == ProfileLoad::Empty, "nothing stored: Empty");
		check(reg.reads == std::vector<std::string>({ SpaceSwitchKey, SpaceSyncKey, SpaceOverrideKey }),
			"nothing stored: SpaceSwitch, then SpaceSync, then OpenVR-SpaceOverride");
		check(!ctx.validProfile, "nothing stored: not calibrated");
	}
	{
		// OpenVR-SpaceOverride, and SpaceSync before 970b77b, saved "" when nothing was calibrated.
		FakeRegistry reg;
		reg.values = { { SpaceSwitchKey, "" }, { SpaceSyncKey, "" }, { SpaceOverrideKey, "" } };
		auto store = reg.Store();
		auto ctx = Context("HMD-SERIAL-1");
		check(store.Load(ctx) == ProfileLoad::Empty, "empty Config values: Empty, like no value");
	}
	{
		FakeRegistry reg;
		reg.values = { { SpaceSyncKey, upstream }, { SpaceOverrideKey, override6604 } };
		auto store = reg.Store();
		auto ctx = Context("HMD-SERIAL-1");
		check(store.Load(ctx) == ProfileLoad::Loaded, "SpaceSync and OpenVR-SpaceOverride: Loaded");
		check(reg.reads == std::vector<std::string>({ SpaceSwitchKey, SpaceSyncKey }), "  read from SpaceSync, OpenVR-SpaceOverride not read");
		check(ctx.chaperone.valid, "  SpaceSync's profile (the one with a chaperone)");
	}
	{
		FakeRegistry reg;
		reg.values = { { SpaceSyncKey, "" }, { SpaceOverrideKey, override6604 } };
		auto store = reg.Store();
		auto ctx = Context("HMD-SERIAL-1");
		check(store.Load(ctx) == ProfileLoad::Loaded, "empty SpaceSync, OpenVR-SpaceOverride: Loaded from OpenVR-SpaceOverride");
		check(!ctx.chaperone.valid && ctx.calibratedScale == 1.0, "  OpenVR-SpaceOverride's profile");
	}
	{
		FakeRegistry reg;
		reg.values = { { SpaceSyncKey, fork } };
		auto store = reg.Store();
		auto ctx = Context("HMD-SERIAL-1");
		store.Load(ctx);
		store.Save(ctx);
		check(reg.writes == std::vector<std::string>({ SpaceSwitchKey }), "imported, then saved: written to SpaceSwitch's key only");
		check(reg.values[SpaceSyncKey] == fork, "  SpaceSync's value unchanged");

		// From then on the upstream key is never read, whatever it holds.
		reg.values[SpaceSyncKey] = upstream;
		reg.reads.clear();
		auto again = reg.Store();
		auto ctx2 = Context("HMD-SERIAL-3");
		check(again.Load(ctx2) == ProfileLoad::Loaded, "after the first save: Loaded");
		check(reg.reads == std::vector<std::string>({ SpaceSwitchKey }), "  only SpaceSwitch's key read");
		equal("  the fork's StrandXR, which upstream's value doesn't have", ctx2.hmdModel, "StrandXR");
	}
	{
		// A SpaceSwitch value that doesn't parse is not empty, so nothing is imported instead.
		FakeRegistry reg;
		reg.values = { { SpaceSwitchKey, "[{\"broken\": " }, { SpaceSyncKey, upstream } };
		auto store = reg.Store();
		auto ctx = Context("HMD-SERIAL-1");
		check(store.Load(ctx) == ProfileLoad::Unreadable, "SpaceSwitch's value broken: Unreadable");
		check(reg.reads == std::vector<std::string>({ SpaceSwitchKey }), "  SpaceSync not read in its place");
	}
}

static void ForkProfiles()
{
	std::printf("\n== this fork before the rename (spacesync-key-fork.json)\n");
	std::string fork = Fixture("spacesync-key-fork.json");
	auto entries = Entries(fork);
	check(entries.size() == 5, "five entries");
	if (entries.size() != 5)
		return;

	FakeRegistry reg;
	reg.values = { { SpaceSyncKey, fork } };
	auto store = reg.Store();

	auto list = store.List();
	check(list.size() == 5, "List: all five headsets");
	if (list.size() == 5)
	{
		equal("List: first", list[0].serial, "HMD-SERIAL-1");
		equal("List: first model", list[0].model, "Meta Quest Pro");
		equal("List: first system", list[0].system, "oculus_virtualdesktop");
		equal("List: third model", list[2].model, "StrandXR");
	}

	{
		auto ctx = Context("HMD-SERIAL-1");
		check(store.Load(ctx) == ProfileLoad::Loaded, "Quest Pro: Loaded");
		check(ctx.validProfile, "Quest Pro: calibrated");
		MatchesEntry("Quest Pro", ctx, entries[0]);
		equal("Quest Pro: model", ctx.hmdModel, "Meta Quest Pro");
		check(ctx.calibrationLatencyValid, "Quest Pro: calibration latency");
		equal("Quest Pro: calLatencyRot", ctx.calibrationLatencyRot, Num(entries[0], "calLatencyRot"));
		check(ctx.calibrationSpotValid, "Quest Pro: calibration spot");
		equal("Quest Pro: calSpotZ", ctx.calibrationSpot.z(), Num(entries[0], "calSpotZ"));
		equal("Quest Pro: tilt history", (double)ctx.tiltHistory.size(), 1);
		equal("Quest Pro: tilt fingerprint", ctx.tiltFingerprint, Str(entries[0], "tiltFingerprint"));
		check(!ctx.chaperone.valid, "Quest Pro: no chaperone");
	}
	{
		auto ctx = Context("");
		check(store.Load(ctx) == ProfileLoad::Loaded, "headset not known yet: Loaded");
		equal("headset not known yet: the most recent one", ctx.hmdSerial, "HMD-SERIAL-1");
	}
	{
		auto ctx = Context("HMD-SERIAL-3");
		check(store.Load(ctx) == ProfileLoad::Loaded, "StrandXR: Loaded");
		check(!Has(entries[2], "validProfile"), "StrandXR: saved before validProfile");
		check(ctx.validProfile, "StrandXR: so counts as calibrated");
		MatchesEntry("StrandXR", ctx, entries[2]);
	}
	{
		auto ctx = Context("HMD-SERIAL-2");
		check(store.Load(ctx) == ProfileLoad::Loaded, "alignment-only entry: Loaded");
		check(!ctx.validProfile, "alignment-only entry: not calibrated");
		equal("alignment-only entry: serial kept", ctx.hmdSerial, "HMD-SERIAL-2");
		check(ctx.alignmentMethod == protocol::AlignmentMethod::Automatic, "alignment-only entry: method");
	}
	{
		auto ctx = Context("SOMEONE-ELSE");
		ctx.continuousSync = true;
		ctx.validProfile = true;
		check(store.Load(ctx) == ProfileLoad::NoHeadsetProfile, "unknown headset: NoHeadsetProfile (every entry is bound)");
		check(!ctx.validProfile, "unknown headset: not calibrated");
		check(ctx.continuousSync, "unknown headset: continuousSync carried over");
	}
	{
		// Shared settings come from the first entry, whichever headset is connected. Every saved entry holds
		// the same ones, so give the connected headset's entry other values to tell them apart.
		auto edited = entries;
		auto &mine = edited[3];
		mine["dynPower"] = picojson::value(!edited[0].at("dynPower").get<bool>());
		mine["dynPowerMode"] = picojson::value(1.0 - Num(edited[0], "dynPowerMode"));
		mine["bsManagement"] = picojson::value(!edited[0].at("bsManagement").get<bool>());
		mine["allowSameSpaceCal"] = picojson::value(!edited[0].at("allowSameSpaceCal").get<bool>());
		mine["lockBaseStations"] = picojson::value(!edited[0].at("lockBaseStations").get<bool>());
		mine["disableVoice"] = picojson::value(!edited[0].at("disableVoice").get<bool>());
		mine["language"] = picojson::value(Num(edited[0], "language") + 1);
		mine["uiScale"] = picojson::value(Num(edited[0], "uiScale") + 0.25);
		mine["calibration_speed"] = picojson::value(Num(edited[0], "calibration_speed") + 1);
		FakeRegistry reg2;
		reg2.values = { { SpaceSwitchKey, Serialize(edited) } };
		auto store2 = reg2.Store();
		auto ctx = Context("HMD-SERIAL-4");
		check(store2.Load(ctx) == ProfileLoad::Loaded, "shared settings: fourth headset loaded");
		equal("shared settings: its own entry", ctx.hmdSerial, "HMD-SERIAL-4");
		auto &first = edited[0];
		check(ctx.dynamicBasestationPower == first.at("dynPower").get<bool>(), "shared settings: dynPower from the first entry");
		equal("shared settings: dynPowerMode from the first entry", ctx.dynamicPowerMode, Num(first, "dynPowerMode"));
		check(ctx.basestationManagement == first.at("bsManagement").get<bool>(), "shared settings: bsManagement from the first entry");
		check(ctx.allowSameSpaceCalibration == first.at("allowSameSpaceCal").get<bool>(), "shared settings: allowSameSpaceCal from the first entry");
		check(ctx.lockBaseStations == first.at("lockBaseStations").get<bool>(), "shared settings: lockBaseStations from the first entry");
		check(ctx.disableVoiceHelp == first.at("disableVoice").get<bool>(), "shared settings: disableVoice from the first entry");
		equal("shared settings: language from the first entry", ctx.language, Num(first, "language"));
		equal("shared settings: uiScale from the first entry", ctx.uiScale, Num(first, "uiScale"));
		equal("shared settings: calibration_speed from the first entry", (double)ctx.calibrationSpeed, Num(first, "calibration_speed"));
	}
	{
		// Loading and saving the Quest Pro, still first, writes back exactly what was read.
		FakeRegistry reg2;
		reg2.values = { { SpaceSyncKey, fork } };
		auto store2 = reg2.Store();
		auto ctx = Context("HMD-SERIAL-1");
		store2.Load(ctx);
		store2.Save(ctx);
		check(reg2.values[SpaceSwitchKey] == fork, "load and save as the Quest Pro: written back byte for byte");
	}
}

static void UpstreamProfiles()
{
	std::printf("\n== upstream SpaceSync ea8fdb1 (spacesync-ea8fdb1*.json)\n");
	std::string calibrated = Fixture("spacesync-ea8fdb1.json");
	auto entries = Entries(calibrated);
	if (entries.size() != 1)
	{
		check(false, "spacesync-ea8fdb1.json: one entry");
		return;
	}
	{
		FakeRegistry reg;
		reg.values = { { SpaceSyncKey, calibrated } };
		auto store = reg.Store();
		auto ctx = Context("HMD-SERIAL-1");
		check(store.Load(ctx) == ProfileLoad::Loaded, "calibrated: Loaded");
		check(ctx.validProfile, "calibrated: calibrated");
		MatchesEntry("calibrated", ctx, entries[0]);
		equal("calibrated: no model (upstream doesn't save it)", ctx.hmdModel, "");
		check(ctx.alignmentMethod == protocol::AlignmentMethod::Automatic, "calibrated: Automatic (upstream doesn't save it)");
		check(ctx.chaperone.valid, "calibrated: chaperone");
		equal("calibrated: chaperone quads", (double)ctx.chaperone.geometry.size(), 1);
		equal("calibrated: wall top corner y", ctx.chaperone.geometry.empty() ? NAN : ctx.chaperone.geometry[0].vCorners[2].v[1], 2.5);
		equal("calibrated: play space width", ctx.chaperone.playSpaceSize.v[0], 2.5);
		equal("calibrated: standing centre m[1][1]", ctx.chaperone.standingCenter.m[1][1], 1);

		auto list = store.List();
		check(list.size() == 1 && list[0].serial == "HMD-SERIAL-1", "calibrated: listed under its serial");

		// Saved: the entry gains SpaceSwitch's keys, keeps the chaperone, upstream's value is untouched.
		store.Save(ctx);
		auto saved = Entries(reg.values[SpaceSwitchKey]);
		check(saved.size() == 1, "saved: one entry");
		if (saved.size() == 1)
		{
			check(Has(saved[0], "alignment_only") && !saved[0].at("alignment_only").get<bool>(), "saved: alignment_only false");
			check(Has(saved[0], "alignmentMethod") && Has(saved[0], "hmd_model"), "saved: SpaceSwitch's keys added");
			check(Has(saved[0], "chaperone"), "saved: chaperone kept");
			for (auto &kv : entries[0])
				check(Has(saved[0], kv.first.c_str()) && saved[0].at(kv.first) == kv.second, "saved: \"" + kv.first + "\" unchanged");
		}
		check(reg.values[SpaceSyncKey] == calibrated, "saved: SpaceSync's value untouched");
	}
	{
		// Upstream binds its profile to the headset serial: under another serial (another streamer) it
		// doesn't apply. "Use another headset's calibration" (LoadOfHeadset) is the way to it.
		FakeRegistry reg;
		reg.values = { { SpaceSyncKey, calibrated } };
		auto store = reg.Store();
		auto ctx = Context("OTHER-STREAMER");
		check(store.Load(ctx) == ProfileLoad::NoHeadsetProfile, "another serial: NoHeadsetProfile");
		check(store.LoadOfHeadset(ctx, "HMD-SERIAL-1"), "another serial: LoadOfHeadset finds it");
		check(ctx.validProfile && ctx.hmdSerial == "HMD-SERIAL-1", "another serial: copied in");
	}

	std::string uncalibrated = Fixture("spacesync-ea8fdb1-uncalibrated.json");
	{
		FakeRegistry reg;
		reg.values = { { SpaceSyncKey, uncalibrated } };
		auto store = reg.Store();
		auto ctx = Context("HMD-NEW");
		ctx.validProfile = true;
		check(store.Load(ctx) == ProfileLoad::Loaded, "uncalibrated: Loaded (no serial, so it stands in for any headset)");
		check(!ctx.validProfile, "uncalibrated: validProfile false is kept");
		equal("uncalibrated: language", ctx.language, 2);
		equal("uncalibrated: uiScale", ctx.uiScale, 1.5);
		check(ctx.disableVoiceHelp, "uncalibrated: voice help off");
		check(!ctx.continuousSync, "uncalibrated: continuousSync as upstream's Clear() left it");

		// Saving binds it to the connected headset, as alignment only, and keeps the settings.
		store.Save(ctx);
		auto saved = Entries(reg.values[SpaceSwitchKey]);
		check(saved.size() == 1, "uncalibrated, saved: one entry");
		if (saved.size() == 1)
		{
			equal("uncalibrated, saved: bound to the connected headset", Str(saved[0], "hmd_serial"), "HMD-NEW");
			check(saved[0].at("alignment_only").get<bool>(), "uncalibrated, saved: alignment only");
			equal("uncalibrated, saved: language", Num(saved[0], "language"), 2);
		}
	}
}

static void SpaceOverrideProfiles()
{
	std::printf("\n== OpenVR-SpaceOverride (spaceoverride-*.json)\n");
	for (const char *name : { "spaceoverride-6604e42.json", "spaceoverride-c143ebb.json" })
	{
		std::string config = Fixture(name);
		auto entries = Entries(config);
		if (entries.size() != 1)
		{
			check(false, std::string(name) + ": one entry");
			continue;
		}
		FakeRegistry reg;
		reg.values = { { SpaceOverrideKey, config } };
		auto store = reg.Store();
		auto ctx = Context("HMD-SERIAL-1");
		std::string n = name;
		check(store.Load(ctx) == ProfileLoad::Loaded, n + ": Loaded");
		check(ctx.validProfile, n + ": calibrated (no validProfile key)");
		MatchesEntry(n, ctx, entries[0]);
		// Keys it never wrote get their defaults.
		equal(n + ": latencyComp", ctx.latencyCompensation, 40);
		equal(n + ": lhSmoothing", ctx.lighthouseSmoothing, 0);
		check(!ctx.followSlamHmd && !ctx.hideHeadTracker && !ctx.stayAligned && !ctx.noHeadTracker, n + ": SpaceSync's options off");
		check(!ctx.calibrationLatencyValid && !ctx.calibrationSpotValid, n + ": no calibration latency or spot");
		equal(n + ": uiScale", ctx.uiScale, 1.25);
		equal(n + ": language", ctx.language, 0);
		check(ctx.basestationManagement && !ctx.lockBaseStations && !ctx.dynamicBasestationPower, n + ": base station settings");
		check(ctx.tiltHistory.empty() && ctx.tiltFingerprint.empty(), n + ": no tilt history");
	}
	{
		std::string config = Fixture("spaceoverride-c143ebb.json");
		FakeRegistry reg;
		reg.values = { { SpaceOverrideKey, config } };
		auto store = reg.Store();
		auto ctx = Context("HMD-SERIAL-1");
		store.Load(ctx);
		equal("c143ebb: targetModelScale falls back to scale", ctx.targetModelScale, ctx.calibratedScale);
		equal("c143ebb: hmdScale", ctx.hmdScale, 1);
		// Known, not fixed: these are not CalibrationContext's defaults (filter off, 5/0.8/1 and 3/1.3/0.6),
		// so a profile without filter settings turns the head filter on.
		check(ctx.headFilterEnabled, "c143ebb: head filter on (known: CalibrationContext has it off)");
		equal("c143ebb: headFilter.minCutoff", ctx.headFilterParams.minCutoff, 2.0);
		equal("c143ebb: headFilter.beta", ctx.headFilterParams.beta, 0.5);
		equal("c143ebb: headFilter.dCutoff", ctx.headFilterParams.dCutoff, 1.0);
		equal("c143ebb: driftFilter.minCutoff", ctx.driftFilterParams.minCutoff, 1.0);
		equal("c143ebb: driftFilter.beta", ctx.driftFilterParams.beta, 0.4);
		equal("c143ebb: driftFilter.dCutoff", ctx.driftFilterParams.dCutoff, 0.85);
		CalibrationContext fresh;
		check(fresh.headFilterEnabled != ctx.headFilterEnabled, "  differs from CalibrationContext's default");
	}
}

// One entry with only the keys every version writes.
static picojson::object Minimal(const std::string &serial)
{
	picojson::object e;
	e["target_tracking_system"] = picojson::value("lighthouse");
	e["hmd_serial"] = picojson::value(serial);
	for (const char *k : { "roll", "yaw", "pitch", "x", "y", "z" })
		e[k] = picojson::value(1.5);
	e["fallbackSlam"] = picojson::value(true);
	e["eAngVel"] = picojson::value(false);
	return e;
}

static ProfileLoad LoadOne(const picojson::object &entry, CalibrationContext &ctx)
{
	FakeRegistry reg;
	reg.values = { { SpaceSwitchKey, Serialize({ entry }) } };
	auto store = reg.Store();
	return store.Load(ctx);
}

static void DefaultsAndLimits()
{
	std::printf("\n== keys left out, and values out of range\n");
	{
		auto ctx = Context("A");
		check(LoadOne(Minimal("A"), ctx) == ProfileLoad::Loaded, "only the required keys: Loaded");
		check(ctx.validProfile, "  calibrated");
		equal("  scale", ctx.calibratedScale, 1);
		equal("  targetModelScale", ctx.targetModelScale, 1);
		equal("  hmdScale", ctx.hmdScale, 1);
		check(ctx.continuousSync, "  continuousSync on");
		check(!ctx.calibratedNoTracker, "  calibratedNoTracker follows noHeadTracker (off)");
		equal("  predictionTime", ctx.predictionTime, 1);
		equal("  calibration_speed (unchanged)", (double)ctx.calibrationSpeed, (double)CalibrationContext::FAST);
		check(!ctx.allowSameSpaceCalibration && !ctx.disableVoiceHelp, "  shared options off");
	}
	{
		auto e = Minimal("A");
		e["noHeadTracker"] = picojson::value(true);
		auto ctx = Context("A");
		LoadOne(e, ctx);
		check(ctx.calibratedNoTracker, "calibratedNoTracker missing: follows noHeadTracker (on)");
	}
	{
		auto e = Minimal("A");
		e["scale"] = picojson::value(1.01);
		auto ctx = Context("A");
		LoadOne(e, ctx);
		equal("targetModelScale missing: scale", ctx.targetModelScale, 1.01);
	}
	{
		auto e = Minimal("A");
		e["targetModelScale"] = picojson::value(0.0);
		e["hmdScale"] = picojson::value(-2.0);
		auto ctx = Context("A");
		LoadOne(e, ctx);
		equal("targetModelScale 0: 1", ctx.targetModelScale, 1);
		equal("hmdScale -2: 1", ctx.hmdScale, 1);
	}
	{
		auto e = Minimal("A");
		e["alignmentMethod"] = picojson::value(2.0);
		e["language"] = picojson::value(9.0);
		e["uiScale"] = picojson::value(3.0);
		e["lhSmoothing"] = picojson::value(-5.0);
		e["latencyComp"] = picojson::value(250.0);
		e["dynPowerMode"] = picojson::value(1.0);
		auto ctx = Context("A");
		LoadOne(e, ctx);
		check(ctx.alignmentMethod == static_cast<protocol::AlignmentMethod>(2), "alignmentMethod 2: kept");
		equal("language 9: 0", ctx.language, 0);
		equal("uiScale 3: 2", ctx.uiScale, 2);
		equal("lhSmoothing -5: 0", ctx.lighthouseSmoothing, 0);
		equal("latencyComp 250: 100", ctx.latencyCompensation, 100);
		equal("dynPowerMode 1", ctx.dynamicPowerMode, 1);
	}
	{
		auto e = Minimal("A");
		e["alignmentMethod"] = picojson::value(3.0);
		e["uiScale"] = picojson::value(0.5);
		e["dynPowerMode"] = picojson::value(2.0);
		e["calibration_speed"] = picojson::value(7.0);
		auto ctx = Context("A");
		LoadOne(e, ctx);
		check(ctx.alignmentMethod == protocol::AlignmentMethod::Automatic, "alignmentMethod 3: Automatic");
		equal("uiScale 0.5: 0.8", ctx.uiScale, 0.8f);
		equal("dynPowerMode 2: 0", ctx.dynamicPowerMode, 0);
		// Known, not fixed: unlike the others, the speed isn't checked. SequencePasses() then returns 1.
		equal("calibration_speed 7: kept (known: not checked)", (double)ctx.calibrationSpeed, 7);
	}
	{
		auto e = Minimal("A");
		picojson::array tilt;
		auto vec = [](double x, double y, double z) {
			picojson::array v{ picojson::value(x), picojson::value(y), picojson::value(z) };
			return picojson::value(v);
		};
		tilt.push_back(vec(0, 2, 0));                  // kept, normalised
		tilt.push_back(vec(0.1, 0.2, 0.1));            // too short: dropped
		tilt.push_back(picojson::value(1.0));          // not a vector: dropped
		tilt.push_back(picojson::value(picojson::array{ picojson::value(0.0), picojson::value(1.0) }));  // two values: dropped
		tilt.push_back(vec(0, 0, 3));                  // kept, normalised
		e["tiltHistory"] = picojson::value(tilt);
		auto ctx = Context("A");
		LoadOne(e, ctx);
		equal("tiltHistory: valid vectors kept", (double)ctx.tiltHistory.size(), 2);
		if (ctx.tiltHistory.size() == 2)
		{
			equal("tiltHistory: normalised", ctx.tiltHistory[0].y(), 1);
			equal("tiltHistory: second", ctx.tiltHistory[1].z(), 1);
		}
	}
}

static void BrokenProfiles()
{
	std::printf("\n== profiles that don't load\n");
	{
		FakeRegistry reg;
		reg.values = { { SpaceSwitchKey, "{\"not\": \"an array\"}" } };
		auto store = reg.Store();
		auto ctx = Context("A");
		ctx.validProfile = true;
		ctx.language = 3;
		check(store.Load(ctx) == ProfileLoad::Unreadable, "not an array: Unreadable");
		check(!ctx.validProfile && ctx.language == 3, "  only validProfile changes");
	}
	{
		// An array element that isn't an object is skipped.
		FakeRegistry reg;
		reg.values = { { SpaceSwitchKey, "[1, " + picojson::value(Minimal("A")).serialize() + "]" } };
		auto store = reg.Store();
		auto ctx = Context("A");
		check(store.Load(ctx) == ProfileLoad::Loaded, "an entry that isn't an object: skipped");
		equal("  list", (double)store.List().size(), 1);
	}
	for (const char *key : { "target_tracking_system", "roll", "x", "z", "fallbackSlam", "eAngVel" })
	{
		auto e = Minimal("A");
		e.erase(key);
		auto ctx = Context("A");
		check(LoadOne(e, ctx) == ProfileLoad::HeadsetUnreadable, std::string("without \"") + key + "\": HeadsetUnreadable");
		check(!ctx.validProfile, "  not calibrated");
	}
	{
		// Known, not fixed: Load parses into ctx itself, so a profile that breaks partway leaves what it read
		// before (LoadOfHeadset parses into a copy).
		auto e = Minimal("A");
		e["tracker_serial"] = picojson::value("LHR-TRACKER1");
		e.erase("eAngVel");
		auto ctx = Context("A");
		LoadOne(e, ctx);
		equal("broken partway (known): serial read", ctx.hmdSerial, "A");
		equal("broken partway (known): tracker read", ctx.trackerSerial, "LHR-TRACKER1");
		equal("broken partway (known): rotation read", ctx.calibratedRotation(0), 1.5);

		FakeRegistry reg;
		reg.values = { { SpaceSwitchKey, Serialize({ e }) } };
		auto store = reg.Store();
		auto other = Context("B");
		other.trackerSerial = "LHR-MINE";
		check(!store.LoadOfHeadset(other, "A"), "broken, LoadOfHeadset: false");
		equal("broken, LoadOfHeadset: ctx untouched", other.trackerSerial, "LHR-MINE");
	}
	{
		auto e = Minimal("A");
		picojson::object chaperone;
		chaperone["auto_apply"] = picojson::value(true);
		chaperone["play_space_size"] = picojson::value(picojson::array{ picojson::value(1.0) });
		e["chaperone"] = picojson::value(chaperone);
		auto ctx = Context("A");
		check(LoadOne(e, ctx) == ProfileLoad::HeadsetUnreadable, "chaperone of the wrong size: HeadsetUnreadable");
	}
}

// Saving over profiles that didn't load, or with something that wouldn't.
static void KeepsWhatIsStored()
{
	std::printf("\n== saving never loses stored profiles\n");
	const std::string backup1 = SpaceSwitchKey + "\\Unreadable 1", backup2 = SpaceSwitchKey + "\\Unreadable 2";
	const std::string both = Serialize({ Minimal("A"), Minimal("B") });
	auto calibrated = [](const char *serial) {
		auto ctx = Context(serial);
		ctx.validProfile = true;
		ctx.hmdSerial = serial;
		return ctx;
	};
	{
		FakeRegistry reg;
		reg.values = { { SpaceSwitchKey, "[" + both } };
		auto store = reg.Store();
		auto ctx = Context("A");
		check(store.Load(ctx) == ProfileLoad::Unreadable, "value that doesn't parse: Unreadable");
		ctx = calibrated("A");
		store.Save(ctx);
		check(reg.values[backup1] == "[" + both, "  copied before the save replaces it");
		equal("  the connected headset saved", (double)Entries(reg.values[SpaceSwitchKey]).size(), 1);
		store.Save(ctx);
		check(!reg.values.count(backup2), "  the next save makes no copy");

		reg.values[SpaceSwitchKey] = "[" + both;
		store.Load(ctx);
		store.Save(ctx);
		check(!reg.values.count(backup2), "the same broken value again: not copied twice");
		reg.values[SpaceSwitchKey] = "{}";
		store.Load(ctx);
		store.Save(ctx);
		equal("another broken value: a copy of its own", reg.values[backup2], "{}");
		check(reg.values[backup1] == "[" + both, "  the first one kept");
	}
	{
		FakeRegistry reg;
		reg.values = { { SpaceSwitchKey, "[" + both } };
		reg.failWritesTo = backup1;
		auto store = reg.Store();
		auto ctx = calibrated("A");
		store.Load(ctx);
		store.Save(ctx);
		check(reg.values[SpaceSwitchKey] == "[" + both, "no copy possible: not replaced");
		reg.failWritesTo.clear();
		store.Save(ctx);
		check(reg.values[backup1] == "[" + both && Entries(reg.values[SpaceSwitchKey]).size() == 1, "  copied and saved once it is");
	}
	{
		FakeRegistry reg;
		reg.values = { { SpaceSwitchKey, "[" + both } };
		auto store = reg.Store();
		auto ctx = calibrated("A");
		store.Save(ctx);
		check(reg.values[backup1] == "[" + both, "saved without loading: copied too");
	}
	{
		// A read that fails isn't an empty value.
		auto a = Minimal("A"), b = Minimal("B");
		a["uiScale"] = b["uiScale"] = picojson::value(1.75);
		const std::string both = Serialize({ a, b });
		FakeRegistry reg;
		reg.values = { { SpaceSwitchKey, both }, { SpaceSyncKey, Fixture("spacesync-ea8fdb1.json") } };
		reg.failReads = true;
		auto store = reg.Store();
		auto ctx = Context("A");
		check(store.Load(ctx) == ProfileLoad::Unreadable, "registry can't be read: Unreadable");
		check(reg.reads == std::vector<std::string>({ SpaceSwitchKey }), "  SpaceSync not read in its place");
		store.Save(ctx);
		check(reg.writes.empty(), "  saving writes nothing");
		reg.failReads = false;
		// As when quitting without having done anything. Twice: the second save doesn't start from a failed read.
		store.Save(ctx);
		store.Save(ctx);
		check(reg.values[SpaceSwitchKey] == both, "  readable again by the next save: both calibrations and shared settings kept");
		check(!reg.values.count(backup1), "  nothing to copy");
		{
			auto fresh = reg.Store();
			auto next = Context("A");
			check(fresh.Load(next) == ProfileLoad::Loaded && next.validProfile, "  A is calibrated after a restart");
		}
		FakeRegistry before = reg;
		ctx = calibrated("A");
		ctx.calibratedTranslation(0) = 9;
		store.Save(ctx);
		auto saved = Entries(reg.values[SpaceSwitchKey]);
		check(saved.size() == 2 && Num(saved[0], "x") == 9 && Str(saved[1], "hmd_serial") == "B", "  A calibrated again instead: saved, B kept");
		check(reg.values[backup1] == both, "  the calibration it replaces, which was never loaded, copied");

		// The user can still remove a profile meanwhile, of either headset.
		for (const char *serial : { "A", "B" })
		{
			FakeRegistry reg2;
			reg2.values = before.values;
			reg2.failReads = true;
			auto store2 = reg2.Store();
			auto ctx2 = Context("A");
			store2.Load(ctx2);
			reg2.failReads = false;
			store2.Save(ctx2);
			store2.Remove(serial);
			store2.Save(ctx2);
			auto left = Entries(reg2.values[SpaceSwitchKey]);
			check(left.size() == 1 && Str(left[0], "hmd_serial") != serial && Num(left[0], "uiScale") == 1.75, std::string("  ") + serial + " removed: only the other one left, as it was");
		}
	}
	{
		FakeRegistry reg;
		reg.failReads = true;
		auto store = reg.Store();
		auto ctx = Context("A");
		store.Load(ctx);
		reg.failReads = false;
		ctx.uiScale = 1.5f;
		store.Save(ctx);
		auto saved = Entries(reg.values[SpaceSwitchKey]);
		check(saved.size() == 1 && Num(saved[0], "uiScale") == 1.5, "readable again, but nothing stored: settings saved as usual");
	}
	{
		FakeRegistry reg;
		reg.values = { { SpaceSwitchKey, both + " x" } };
		reg.failReads = true;
		auto store = reg.Store();
		auto ctx = Context("A");
		store.Load(ctx);
		reg.failReads = false;
		store.Save(ctx);
		check(reg.values[SpaceSwitchKey] == both && reg.values[backup1] == both + " x", "readable again, with something after the profiles: copied before the save drops it");
	}
	{
		auto broken = Minimal("A");
		broken.erase("eAngVel");
		const std::string stored = Serialize({ broken, Minimal("B") });
		FakeRegistry reg;
		reg.values = { { SpaceSwitchKey, stored } };
		auto store = reg.Store();
		auto ctx = Context("B");
		check(store.Load(ctx) == ProfileLoad::Loaded, "B, with a broken entry for A: Loaded");
		store.Save(ctx);
		auto saved = Entries(reg.values[SpaceSwitchKey]);
		check(!reg.values.count(backup1) && saved.size() == 2 && Num(saved[1], "roll") == 1.5, "  A's entry stays as it is, no copy needed");
		const std::string before = reg.values[SpaceSwitchKey];
		ctx = Context("A");
		check(store.Load(ctx) == ProfileLoad::HeadsetUnreadable, "A itself: HeadsetUnreadable");
		store.Save(ctx);
		check(reg.values[backup1] == before, "  copied before the save replaces A's entry");
		equal("  B kept", (double)Entries(reg.values[SpaceSwitchKey]).size(), 2);
	}
	for (const std::string &rest : { std::string(" ") + Serialize({ Minimal("C") }), std::string(" x"), std::string(" \r\n\t\0", 5) })
	{
		// picojson reads the first array and ignores what follows.
		const bool blank = rest.find_first_not_of(std::string(" \r\n\t\0", 5)) == std::string::npos;
		FakeRegistry reg;
		reg.values = { { SpaceSwitchKey, both + rest } };
		auto store = reg.Store();
		auto ctx = Context("A");
		check(store.Load(ctx) == ProfileLoad::Loaded && ctx.validProfile, blank ? "blanks after the profiles: Loaded" : "something else after the profiles: Loaded all the same");
		store.Save(ctx);
		check(blank ? !reg.values.count(backup1) : reg.values[backup1] == both + rest, blank ? "  no copy needed" : "  copied before the save drops it");
		equal("  A and B kept", (double)Entries(reg.values[SpaceSwitchKey]).size(), 2);
	}
	{
		const std::string stored = "[1, " + picojson::value(Minimal("A")).serialize() + "]";
		FakeRegistry reg;
		reg.values = { { SpaceSwitchKey, stored } };
		auto store = reg.Store();
		auto ctx = Context("A");
		store.Load(ctx);
		store.Save(ctx);
		check(reg.values[backup1] == stored, "an entry that isn't an object: copied before the save drops it");
	}
	for (int where = 0; where < 3; ++where)
	{
		const char *what = where == 0 ? "NaN position" : where == 1 ? "NaN tilt history" : "infinite shared setting";
		FakeRegistry reg;
		reg.values = { { SpaceSwitchKey, both } };
		auto store = reg.Store();
		auto ctx = Context("A");
		store.Load(ctx);
		const auto good = ctx;
		if (where == 0) ctx.calibratedTranslation(0) = NAN;
		if (where == 1) ctx.tiltHistory.push_back(Eigen::Vector3d(NAN, 0, 0));
		if (where == 2) ctx.uiScale = INFINITY;
		store.Save(ctx);
		check(reg.writes.empty(), std::string(what) + ": nothing written");
		ctx = good;
		ctx.language = 2;
		store.Save(ctx);
		auto saved = Entries(reg.values[SpaceSwitchKey]);
		check(saved.size() == 2 && Num(saved[1], "language") == 2, "  gone by the next save: saved, B kept");
	}
	{
		FakeRegistry reg;
		reg.values = { { SpaceSwitchKey, both } };
		auto store = reg.Store();
		auto ctx = Context("A");
		store.Load(ctx);
		store.Remove("B");
		reg.failWritesTo = SpaceSwitchKey;
		store.Save(ctx);
		reg.failWritesTo.clear();
		store.Save(ctx);
		equal("a write that fails: the next save still removes B", (double)Entries(reg.values[SpaceSwitchKey]).size(), 1);
		check(!reg.values.count(backup1), "  no copy of profiles that loaded");
	}
}

static void Bookkeeping()
{
	std::printf("\n== per-headset entries on save\n");
	{
		CalibrationContext fresh;
		check(fresh.calibratedRotation.isZero(0) && fresh.calibratedTranslation.isZero(0), "a new context: no rotation or translation");
		fresh.calibratedRotation.setConstant(7);
		fresh.calibratedTranslation.setConstant(7);
		fresh.Clear();
		check(fresh.calibratedRotation.isZero(0) && fresh.calibratedTranslation.isZero(0), "Clear(): rotation and translation zeroed");
	}
	FakeRegistry reg;
	auto a = Minimal("A");
	a["hmd_model"] = picojson::value("Headset A");
	auto unbound = Minimal("");
	auto b = Minimal("B");
	reg.values = { { SpaceSwitchKey, Serialize({ a, unbound, b }) } };

	{
		auto store = reg.Store();
		auto ctx = Context("C");
		check(store.Load(ctx) == ProfileLoad::Loaded, "unbound entry: stands in for a new headset");
		check(ctx.validProfile && ctx.hmdSerial.empty(), "  calibrated, no serial yet");
		ctx.hmdSerial = "C";
		ctx.language = 1;
		store.Save(ctx);
		auto saved = Entries(reg.values[SpaceSwitchKey]);
		check(saved.size() == 3, "  saved: bound to C, the unbound one gone");
		if (saved.size() == 3)
		{
			equal("  first: the saved headset", Str(saved[0], "hmd_serial"), "C");
			equal("  then A", Str(saved[1], "hmd_serial"), "A");
			equal("  then B", Str(saved[2], "hmd_serial"), "B");
			for (auto &e : saved)
				equal("  language written into " + Str(e, "hmd_serial"), Num(e, "language"), 1);
			check(!Has(saved[1], "alignment_only"), "  A's own keys untouched");
		}
	}
	{
		// Saving any headset drops an unbound entry, even when it didn't load it.
		FakeRegistry reg2;
		reg2.values = { { SpaceSwitchKey, Serialize({ a, unbound }) } };
		auto store = reg2.Store();
		auto ctx = Context("A");
		store.Load(ctx);
		store.Save(ctx);
		auto saved = Entries(reg2.values[SpaceSwitchKey]);
		check(saved.size() == 1 && Str(saved[0], "hmd_serial") == "A", "saving A drops the unbound entry too");
	}
	{
		auto store = reg.Store();
		auto ctx = Context("A");
		store.Load(ctx);
		equal("A loaded", ctx.hmdModel, "Headset A");
		// Remove Calibration: the profile goes, an alignment-only entry keeps the headset's settings.
		store.Remove("A");
		ctx.Clear();
		store.Save(ctx);
		auto saved = Entries(reg.values[SpaceSwitchKey]);
		check(saved.size() == 3, "removed and saved: still three entries");
		if (!saved.empty())
		{
			equal("  first: A again", Str(saved[0], "hmd_serial"), "A");
			check(saved[0].at("alignment_only").get<bool>(), "  as alignment only");
			check(saved[0].at("validProfile").is<bool>() && !saved[0].at("validProfile").get<bool>(), "  not calibrated");
			// Clear() zeroes the calibration, so no leftover memory is saved with it.
			for (const char *k : { "roll", "yaw", "pitch", "x", "y", "z" })
				equal(std::string("  ") + k + " zeroed", Num(saved[0], k), 0);
		}
		auto list = store.List();
		equal("  listed", (double)list.size(), 3);
	}
	{
		// No headset connected and nothing left: a settings-only entry keeps the shared settings.
		FakeRegistry reg3;
		reg3.values = { { SpaceSwitchKey, Serialize({ Minimal("A") }) } };
		auto store = reg3.Store();
		auto ctx = Context("");
		store.Load(ctx);
		store.Remove("A");
		ctx.Clear();
		ctx.validProfile = false;
		ctx.uiScale = 1.75f;
		store.Save(ctx);
		auto saved = Entries(reg3.values[SpaceSwitchKey]);
		check(saved.size() == 1 && saved[0].at("settings_only").get<bool>(), "nothing left: one settings-only entry");
		check(store.List().empty(), "  not listed as a headset");

		auto again = reg3.Store();
		auto fresh = Context("A");
		check(again.Load(fresh) == ProfileLoad::NoHeadsetProfile, "  loaded again: NoHeadsetProfile");
		equal("  shared settings kept", fresh.uiScale, 1.75);
	}
	{
		FakeRegistry reg4;
		reg4.values = { { SpaceSwitchKey, Serialize({ Minimal("A") }) } };
		auto store = reg4.Store();
		auto ctx = Context("Z");
		check(!store.LoadOfHeadset(ctx, "Q"), "LoadOfHeadset of an unknown serial: false");
	}
}

int main(int argc, char **argv)
{
	if (argc != 2)
	{
		std::printf("usage: profile_import_test <tests/profiles, or a file in it>\n");
		return 2;
	}
	FixtureDir = argv[1];
	// Under Bazel on Windows the data files are only listed in the runfiles manifest.
	const char *manifest = std::getenv("RUNFILES_MANIFEST_FILE");
	if (!std::filesystem::exists(FixtureDir) && manifest)
	{
		std::ifstream in(manifest);
		std::string line, want = std::string("_main/") + argv[1] + " ";
		while (std::getline(in, line))
			if (line.rfind(want, 0) == 0)
				FixtureDir = line.substr(want.size());
	}
	if (std::filesystem::is_regular_file(FixtureDir))
		FixtureDir = FixtureDir.parent_path();

	ImportOrder();
	ForkProfiles();
	UpstreamProfiles();
	SpaceOverrideProfiles();
	DefaultsAndLimits();
	BrokenProfiles();
	KeepsWhatIsStored();
	Bookkeeping();

	std::printf("\n%s (%d failure%s)\n", failures ? "FAILED" : "PASSED", failures, failures == 1 ? "" : "s");
	return failures ? 1 : 0;
}
