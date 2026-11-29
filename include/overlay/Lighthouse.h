// SPDX-License-Identifier: AGPL-3.0-only
// Added by Shinyflvres, 2026-09-25. Part of SpaceSync, a modified version of OpenVR-SpaceOverride by Nyabsi (AGPL-3.0). See NOTICE.md

#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace lighthouse
{
	enum class Power { Unknown = -1, Sleep = 0, Awake = 1, Standby = 2 };

	struct Station
	{
		uint64_t address = 0;
		std::string name;
		Power state = Power::Unknown;
		bool busy = false;
		std::string error;
		int rssi = 0;
	};

	void Init();
	void Shutdown();
	void EnsureScanning();
	bool Scanning();
	bool Available();
	std::string AvailabilityError();
	std::vector<Station> Stations();
	// automatic: sent on SpaceSwitch's own initiative (auto-wake, Dynamic Power, exit), and so skipped
	// unless AutomaticPowerAllowed() still holds when the command is about to be sent.
	void RequestPower(uint64_t address, Power mode, bool automatic = false);
	void RequestPowerAll(Power mode, bool automatic = false);
	void RequestRefresh(uint64_t address);
	void SetAutoWake(bool enabled);
	// False while SpaceSync may be using the stations: its overlay process runs, or its driver is loaded in
	// vrserver. Looked up fresh on every call; anything that can't be determined counts as false, leaving
	// the stations alone. Manual requests are not affected. Needs no Init (no Bluetooth).
	bool AutomaticPowerAllowed();
	enum class PowerGuard { Allowed, UpstreamOverlay, UpstreamDriver, Unknown };
	struct PowerGuardResult
	{
		PowerGuard guard = PowerGuard::Unknown;
		int vrservers = 0;            // vrserver.exe processes found
		unsigned long error = 0;      // GetLastError() when guard is Unknown
		const char* step = "";        // what failed when guard is Unknown
	};
	// AutomaticPowerAllowed() with its reason, for diagnostics (SpaceSwitch.exe -checkpowerguard).
	PowerGuardResult CheckPowerGuard();
	void SetManaged(bool enabled);
	bool Managed();
	void PowerDownAllAndWait(Power mode, int timeoutMs);
	void BeginPowerDownAll(Power mode);
	bool Idle();
	void Note(const char* message);
}
