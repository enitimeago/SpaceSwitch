// SPDX-License-Identifier: AGPL-3.0-only
// Which old lock file is imported: SpaceSwitch's own before SpaceSync's, the newest of each kind,
// nothing that does not exist, and nothing damaged, unreadable or empty.
#include "LockFileLocation.h"
#include <chrono>
#include <cstdio>
#include <fstream>

namespace fs = std::filesystem;

static int failures = 0;
static void check(bool ok, const char* what)
{
	if (!ok)
	{
		std::printf("FAILED: %s\n", what);
		failures++;
	}
}

static void write(const fs::path& p, const std::string& text, int ageSeconds)
{
	fs::create_directories(p.parent_path());
	std::ofstream(p, std::ios::binary) << text;
	fs::last_write_time(p, fs::file_time_type::clock::now() - std::chrono::seconds(ageSeconds));
}

static const std::string kStation = "LHB-11111111 1 0 0 0 0.5 2.0 -1.0\n";
static const std::string kOther = "LHB-22222222 0 1 0 0 1.5 2.5 0.5\n";

static bool imports(const std::vector<fs::path>& dirs, fs::path& from, size_t& stations)
{
	std::vector<lockfile::Record> records;
	lockfile::Import chosen{};
	std::vector<lockfile::Import> skipped;
	bool ok = lockfile::ImportBest(lockfile::OldFiles(dirs), records, chosen, skipped);
	from = chosen.path;
	stations = records.size();
	return ok;
}

int main()
{
	const fs::path root = fs::temp_directory_path() / ("spaceswitch-lockfile-test-" + std::to_string(GetCurrentProcessId()));
	fs::remove_all(root);
	const fs::path a = root / "a", b = root / "b";
	fs::create_directories(a);
	fs::create_directories(b);
	const std::vector<fs::path> dirs = { a, b };
	fs::path from;
	size_t stations = 0;

	check(lockfile::OldFiles(dirs).empty(), "no old files when none exist");
	check(!imports(dirs, from, stations), "nothing imported when none exist");

	write(a / UPSTREAM_LOCK_FILE, "SpaceSyncLock 1\n" + kStation, 0);
	auto found = lockfile::OldFiles(dirs);
	check(found.size() == 1 && !found[0].own && std::string(found[0].header) == UPSTREAM_LOCK_HEADER, "SpaceSync's file is found with its header");
	check(imports(dirs, from, stations) && from == a / UPSTREAM_LOCK_FILE && stations == 1, "SpaceSync's file is imported");

	// An older SpaceSwitch file still wins over a newer SpaceSync one: it is this fork's own latest state.
	write(a / BRAND_LOCK_FILE, "SpaceSwitchLock 1\n" + kStation + kOther, 3600);
	check(imports(dirs, from, stations) && from == a / BRAND_LOCK_FILE && stations == 2, "SpaceSwitch's own old file comes first");

	// Within one kind, the most recently written copy wins.
	write(b / BRAND_LOCK_FILE, "SpaceSwitchLock 1\n" + kOther, 60);
	check(imports(dirs, from, stations) && from == b / BRAND_LOCK_FILE && stations == 1, "the newest copy of a kind wins");

	// A damaged newest copy is skipped in favour of the next good one, never imported half-read.
	write(b / BRAND_LOCK_FILE, "", 60);
	check(imports(dirs, from, stations) && from == a / BRAND_LOCK_FILE && stations == 2, "an empty newest copy is skipped");
	write(b / BRAND_LOCK_FILE, "SpaceSwitchLock 1\n" + kOther + "LHB-33333333 1 0 0", 60);
	check(imports(dirs, from, stations) && from == a / BRAND_LOCK_FILE && stations == 2, "a truncated record makes a copy damaged");
	write(b / BRAND_LOCK_FILE, "SpaceSyncLock 1\n" + kOther, 60);
	check(imports(dirs, from, stations) && from == a / BRAND_LOCK_FILE, "a copy with the wrong header is skipped");
	// A valid file with no stations is a real state (a calibration that found no base stations saves it):
	// it wins, so an older copy's stale positions can't come back.
	write(b / BRAND_LOCK_FILE, "SpaceSwitchLock 1\n", 60);
	check(imports(dirs, from, stations) && from == b / BRAND_LOCK_FILE && stations == 0, "a newest copy without stations wins over older positions");

	// Migration: imported once, saved as our own file (even with no stations), and a restart reads only that.
	{
		const fs::path own = root / "new" / BRAND_LOCK_FILE;
		fs::create_directories(own.parent_path());
		int scans = 0;
		auto candidates = [&] { scans++; return lockfile::OldFiles(dirs); };
		std::vector<lockfile::Record> first;
		auto r1 = lockfile::Load(own, candidates, first);
		check(r1.own == lockfile::ReadResult::Missing && r1.imported && r1.saved && r1.chosen.path == b / BRAND_LOCK_FILE && first.empty(),
			"first start imports the newest valid copy and saves it");
		check(fs::exists(own) && fs::file_size(own) > 0, "the empty state is written as a real file, not left missing");

		std::vector<lockfile::Record> second;
		auto r2 = lockfile::Load(own, candidates, second);
		check(r2.own == lockfile::ReadResult::Ok && !r2.imported && second.empty() && scans == 1,
			"a restart reads our own file and does not import again");

		// The same with stations: they survive the restart unchanged.
		fs::remove(own);
		write(b / BRAND_LOCK_FILE, "SpaceSwitchLock 1\n" + kStation + kOther, 60);
		std::vector<lockfile::Record> third, fourth;
		lockfile::Load(own, candidates, third);
		auto r4 = lockfile::Load(own, candidates, fourth);
		check(!r4.imported && fourth.size() == 2 && fourth[0].serial == third[0].serial && fourth[1].v[6] == third[1].v[6],
			"imported stations survive a restart");
	}

	// Read on its own: a damaged file still yields the records before the damage, for our current file.
	std::vector<lockfile::Record> records;
	write(root / "partial.txt", "SpaceSwitchLock 1\n" + kStation + "LHB-33333333 1 0", 0);
	check(lockfile::Read(root / "partial.txt", "SpaceSwitchLock", records) == lockfile::ReadResult::Damaged && records.size() == 1,
		"a damaged file keeps the records before the damage");
	records.clear();
	check(lockfile::Read(root / "missing.txt", "SpaceSwitchLock", records) == lockfile::ReadResult::Missing, "a missing file reads as Missing");
	write(root / "ok.txt", "SpaceSwitchLock 1\n" + kStation, 0);
	check(lockfile::Read(root / "ok.txt", "SpaceSwitchLock", records) == lockfile::ReadResult::Ok && records.size() == 1
		&& records[0].serial == "LHB-11111111" && records[0].v[4] == 0.5 && records[0].v[6] == -1.0, "a good file reads every value");

	auto path = lockfile::Path();
	check(path.filename() == BRAND_LOCK_FILE && path.parent_path().filename() == BRAND_APPDATA_DIR && path.is_absolute(),
		"the lock file lives in %LOCALAPPDATA%\\SpaceSwitch");

	fs::remove_all(root);
	if (failures)
		return 1;
	std::puts("lock file location, import order and damaged-file fallback passed");
	return 0;
}
