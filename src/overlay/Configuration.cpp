// SPDX-License-Identifier: AGPL-3.0-only
// Modified by Shinyflvres, 2026-08-23. Part of SpaceSync, a modified version of OpenVR-SpaceOverride by Nyabsi (AGPL-3.0). See NOTICE.md

#include "Configuration.h"
#include "Localization.h"

#include <Windows.h>

#include <iostream>
#include <stdexcept>
#include <string>

static void LogRegistryResult(LSTATUS result)
{
	char *message;
	FormatMessageA(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_ALLOCATE_BUFFER, 0, result, LANG_USER_DEFAULT, (LPSTR)&message, 0, NULL);
	std::cerr << "Opening registry key: " << message << std::endl;
}

static std::string ReadRegistryValue(const char *key)
{
	DWORD size = 0;
	auto result = RegGetValueA(HKEY_CURRENT_USER_LOCAL_SETTINGS, key, "Config", RRF_RT_REG_SZ, 0, 0, &size);
	if (result == ERROR_FILE_NOT_FOUND)
		return "";
	if (result != ERROR_SUCCESS)
	{
		LogRegistryResult(result);
		throw std::runtime_error(std::string("can't read ") + key);
	}

	std::string str;
	str.resize(size);

	result = RegGetValueA(HKEY_CURRENT_USER_LOCAL_SETTINGS, key, "Config", RRF_RT_REG_SZ, 0, &str[0], &size);
	if (result != ERROR_SUCCESS)
	{
		LogRegistryResult(result);
		throw std::runtime_error(std::string("can't read ") + key);
	}

	str.resize(size - 1);
	return str;
}

static bool WriteRegistryValue(const char *key, const std::string &str)
{
	HKEY hkey;
	auto result = RegCreateKeyExA(HKEY_CURRENT_USER_LOCAL_SETTINGS, key, 0, REG_NONE, 0, KEY_ALL_ACCESS, 0, &hkey, 0);
	if (result != ERROR_SUCCESS)
	{
		LogRegistryResult(result);
		return false;
	}

	DWORD size = str.size() + 1;

	result = RegSetValueExA(hkey, "Config", 0, REG_SZ, reinterpret_cast<const BYTE*>(str.c_str()), size);
	if (result != ERROR_SUCCESS)
		LogRegistryResult(result);

	RegCloseKey(hkey);
	return result == ERROR_SUCCESS;
}

static ProfileStore Store(ReadRegistryValue, WriteRegistryValue);

void LoadProfile(CalibrationContext &ctx)
{
	ProfileLoad result = Store.Load(ctx);
	if (result != ProfileLoad::Unreadable && result != ProfileLoad::Empty)
		loc::SetLanguage((loc::Lang)ctx.language);
}

void SaveProfile(CalibrationContext &ctx)
{
	Store.Save(ctx);
}

std::vector<HeadsetProfileInfo> ListHeadsetProfiles()
{
	return Store.List();
}

bool LoadProfileOfHeadset(CalibrationContext &ctx, const std::string &serial)
{
	return Store.LoadOfHeadset(ctx, serial);
}

void RemoveHeadsetProfile(const std::string &serial)
{
	Store.Remove(serial);
}
