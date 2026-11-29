// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

// Where the base station lock references live. Upstream SpaceSync keeps them in a path relative to
// vrserver's working directory, which depends on how SteamVR was started (SteamVR\ or SteamVR\bin\win64),
// so the references seemed to vanish or roll back between launches. SpaceSwitch keeps them in
// %LOCALAPPDATA%\SpaceSwitch, and imports the old files once.

#include "Brand.h"

#include <windows.h>
#include <shlobj.h>

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <filesystem>
#include <string>
#include <system_error>
#include <vector>

namespace lockfile
{
	// %LOCALAPPDATA%\SpaceSwitch\spaceswitch_lock.txt, creating the folder. Falls back to the old relative
	// path only if the folder can't be found. Never call this while the DLL is loading (a global's
	// constructor runs under the loader lock, where known-folder lookups can deadlock): resolve on first use.
	inline std::filesystem::path Path()
	{
		PWSTR local = nullptr;
		std::filesystem::path dir;
		if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &local)))
			dir = std::filesystem::path(local) / BRAND_APPDATA_DIR;
		CoTaskMemFree(local);
		if (dir.empty())
			return BRAND_LOCK_FILE;
		std::error_code ec;
		std::filesystem::create_directories(dir, ec);
		return dir / BRAND_LOCK_FILE;
	}

	struct Import
	{
		std::filesystem::path path;
		const char* header; // first word of the file, which identifies its format
		bool own;           // written by an earlier SpaceSwitch build, not by SpaceSync
	};

	// Existing old lock files in dirs, best first: SpaceSwitch's own before SpaceSync's, and within each
	// kind the most recently written, which holds the latest references.
	inline std::vector<Import> OldFiles(const std::vector<std::filesystem::path>& dirs)
	{
		std::error_code ec;
		struct Found { Import import; std::filesystem::file_time_type written; };
		std::vector<Found> found;
		const struct { const char* name; const char* header; bool own; } kinds[] = {
			{ BRAND_LOCK_FILE, BRAND_NAME "Lock", true },
			{ UPSTREAM_LOCK_FILE, UPSTREAM_LOCK_HEADER, false },
		};
		for (const auto& kind : kinds)
			for (const auto& dir : dirs)
			{
				if (dir.empty())
					continue;
				auto file = dir / kind.name;
				auto written = std::filesystem::last_write_time(file, ec);
				if (ec)
					continue;
				bool seen = false;
				for (const auto& f : found)
					seen = seen || std::filesystem::equivalent(f.import.path, file, ec);
				if (!seen)
					found.push_back({ { file, kind.header, kind.own }, written });
			}
		std::stable_sort(found.begin(), found.end(), [](const Found& a, const Found& b) {
			return a.import.own != b.import.own ? a.import.own : a.written > b.written;
		});
		std::vector<Import> out;
		for (const auto& f : found)
			out.push_back(f.import);
		return out;
	}

	// Everywhere the old relative path could have landed: the working directory, vrserver's folder
	// (SteamVR\bin\win64) and SteamVR's root.
	inline std::vector<Import> OldFiles()
	{
		std::vector<std::filesystem::path> dirs;
		std::error_code ec;
		dirs.push_back(std::filesystem::current_path(ec));
		wchar_t exe[MAX_PATH * 4] = {};
		DWORD n = GetModuleFileNameW(nullptr, exe, (DWORD)std::size(exe));
		if (n > 0 && n < std::size(exe))
		{
			auto bin = std::filesystem::path(exe).parent_path();
			dirs.push_back(bin);
			dirs.push_back(bin.parent_path().parent_path());
		}
		return OldFiles(dirs);
	}

	// One station's reference: serial, then rotation (w x y z) and translation (x y z).
	struct Record
	{
		std::string serial;
		double v[7];
	};

	enum class ReadResult { Ok, Missing, Unreadable, Damaged };

	// Reads a lock file whose first line is "<header> 1". Damaged: wrong header or version, or a record cut
	// short; records before the damage are still in out.
	inline ReadResult Read(const std::filesystem::path& path, const char* header, std::vector<Record>& out)
	{
		errno = 0;
		FILE* f = _wfopen(path.c_str(), L"r");
		if (!f)
			return errno == ENOENT ? ReadResult::Missing : ReadResult::Unreadable;
		ReadResult result = ReadResult::Damaged;
		char word[64];
		int version = 0;
		if (std::fscanf(f, "%63s %d", word, &version) == 2 && std::string(word) == header && version == 1)
		{
			for (;;)
			{
				char serial[128];
				Record r;
				int got = std::fscanf(f, "%127s %lf %lf %lf %lf %lf %lf %lf", serial, &r.v[0], &r.v[1], &r.v[2], &r.v[3], &r.v[4], &r.v[5], &r.v[6]);
				if (got == 8)
				{
					r.serial = serial;
					out.push_back(r);
					continue;
				}
				if (got == EOF && !std::ferror(f))
					result = ReadResult::Ok;
				break;
			}
		}
		std::fclose(f);
		return result;
	}

	// The first candidate that reads cleanly. A valid file with no stations counts: a calibration that found
	// no base stations saves exactly that, and it must not let an older copy's stale positions back in.
	// Damaged (including zero-byte) or unreadable candidates are skipped and listed in skipped, so they can't
	// hide a good older copy or be imported half-read.
	inline bool ImportBest(const std::vector<Import>& candidates, std::vector<Record>& out, Import& chosen, std::vector<Import>& skipped)
	{
		for (const auto& c : candidates)
		{
			std::vector<Record> records;
			if (Read(c.path, c.header, records) == ReadResult::Ok)
			{
				out = std::move(records);
				chosen = c;
				return true;
			}
			skipped.push_back(c);
		}
		return false;
	}

	// Writes the lock file in its one format: "<BRAND_NAME>Lock 1", then a line per station.
	inline bool Write(const std::filesystem::path& path, const std::vector<Record>& records)
	{
		FILE* f = _wfopen(path.c_str(), L"w");
		if (!f)
			return false;
		std::fprintf(f, BRAND_NAME "Lock 1\n");
		for (const auto& r : records)
			std::fprintf(f, "%s %.9f %.9f %.9f %.9f %.9f %.9f %.9f\n", r.serial.c_str(), r.v[0], r.v[1], r.v[2], r.v[3], r.v[4], r.v[5], r.v[6]);
		return std::fclose(f) == 0;
	}

	struct LoadResult
	{
		ReadResult own = ReadResult::Missing; // how our own file read
		bool imported = false;                // own was missing and an old file was imported
		bool saved = false;                   // the import was written to our own file
		Import chosen{};
		std::vector<Import> skipped;
	};

	// Reads our own file; while it does not exist at all (not when it merely can't be opened), imports the
	// best old file from candidates() and saves it as our own right away, even with no stations, so the
	// migration happens once. Our own file is read leniently: a damaged one keeps the records before the
	// damage. Old files are never written.
	template<class Candidates>
	inline LoadResult Load(const std::filesystem::path& own, Candidates candidates, std::vector<Record>& out)
	{
		LoadResult r;
		r.own = Read(own, BRAND_NAME "Lock", out);
		if (r.own != ReadResult::Missing)
			return r;
		r.imported = ImportBest(candidates(), out, r.chosen, r.skipped);
		if (r.imported)
			r.saved = Write(own, out);
		return r;
	}

	// For log lines; never throws on characters the narrow code page can't show.
	inline std::string Display(const std::filesystem::path& p)
	{
		const std::wstring w = p.wstring();
		int len = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
		std::string s(len > 0 ? len : 0, '\0');
		if (len > 0)
			WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), s.data(), len, nullptr, nullptr);
		return s;
	}
}
