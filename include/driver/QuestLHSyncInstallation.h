// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include "QuestLHSyncEmbedded.h"
#include "StandaloneCameraDrivers.h"
#include "json.h"
#include <filesystem>
#include <fstream>
#include <sstream>
#include <stdexcept>
namespace qlhs {
inline bool ReadJson(const std::filesystem::path& path, JVal& out) {
  std::ifstream file(path, std::ios::binary);
  if (!file) return false;
  std::ostringstream text; text << file.rdbuf();
  return !file.bad() && JParse(text.str(), out);
}
inline bool InstalledAt(const std::filesystem::path& root) {
  std::error_code error;
  auto file = root / "driver.vrdrivermanifest";
  if (!std::filesystem::exists(file, error)) {
    if (error) throw std::runtime_error("manifest access failed");
    return false;
  }
  JVal manifest;
  if (!ReadJson(file, manifest)) throw std::runtime_error("manifest unreadable");
  auto name = manifest.get("name");
  if (!name || name->t != JVal::Str) return false;
  for (const auto& driver : StandaloneCameraDrivers) {
    if (name->s != driver.name) continue;
    std::error_code ec;
    auto dll = root / "bin/win64" / driver.dll;
    bool exists = std::filesystem::exists(dll, ec);
    if (ec) throw std::runtime_error("DLL access failed");
    return exists && std::filesystem::is_regular_file(dll);
  }
  return false;
}
// Failure to inspect registration is conservative too: no shared-state initialisation.
inline InitReason InspectRegistration(const std::filesystem::path& path) {
  JVal paths;
  if (!ReadJson(path, paths)) return InitReason::Unreadable;
  auto external = paths.get("external_drivers");
  if (external && external->t != JVal::Arr && external->t != JVal::Null) return InitReason::Unreadable;
  if (external) for (const auto& entry : external->a) {
    if (entry.t != JVal::Str) return InitReason::Unreadable;
    if (InstalledAt(std::filesystem::u8path(entry.s))) return InitReason::Installed;
  }
  auto runtimes = paths.get("runtime");
  if (!runtimes || runtimes->t != JVal::Arr || runtimes->a.empty()) return InitReason::Unreadable;
  for (const auto& runtime : runtimes->a) {
    if (runtime.t != JVal::Str) return InitReason::Unreadable;
    std::error_code ec;
    auto drivers = std::filesystem::u8path(runtime.s) / "drivers";
    std::filesystem::directory_iterator it(drivers, ec), end;
    if (ec) return InitReason::Unreadable;
    for (; it != end; it.increment(ec)) {
      if (ec) return InitReason::Unreadable;
      if (InstalledAt(it->path())) return InitReason::Installed;
    }
    if (ec) return InitReason::Unreadable;
  }
  return InitReason::Running;
}
}
