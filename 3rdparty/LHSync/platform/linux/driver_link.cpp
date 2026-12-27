#include "platform/driver_link.h"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>

namespace fs = std::filesystem;

namespace lhsync {
namespace platform {

namespace {

constexpr const char kBin[] = "drivers/lighthouse/bin/linux64", kDriver[] = "driver_lighthouse.so",
                     kReal[] = "driver_lighthouse.real.so";

// As Monado finds it: in the library folders of Steam that are there.
std::string FindSteamVr(const std::string &steam) {
  std::ifstream f(steam + "/steamapps/libraryfolders.vdf");
  std::stringstream s;
  s << f.rdbuf();
  const std::string text = s.str();
  for (size_t at = 0; (at = text.find("\"path\"", at)) != std::string::npos;) {
    const size_t from = text.find('"', at + 6), to = from == std::string::npos ? from : text.find('"', from + 1);
    if (to == std::string::npos) break;
    const std::string dir = text.substr(from + 1, to - from - 1) + "/steamapps/common/SteamVR";
    std::error_code ec;
    if (fs::is_directory(dir, ec)) return dir;
    at = to;
  }
  return "";
}

// dir as links to what real has, without the one named except.
bool Links(const fs::path &real, const fs::path &dir, const std::set<std::string> &except, std::error_code &ec) {
  fs::create_directories(dir, ec);
  for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec))
    if (it->is_symlink()) fs::remove(it->path(), ec);
  for (fs::directory_iterator it(real, ec), end; !ec && it != end; it.increment(ec))
    if (const std::string name = it->path().filename().string(); !except.count(name)) fs::create_symlink(it->path(), dir / name, ec);
  return !ec;
}

}  // namespace

bool DriverLink::Active() const {
  const char *p = getenv("STEAMVR_PATH");
  std::error_code ec;
  return p && *p && fs::equivalent(p, Folder(), ec) && fs::exists(fs::path(p) / kBin / kReal, ec);
}

bool DriverLink::Enable(std::string *error) const {
  auto fail = [error](const std::string &why) {
    if (error) *error = why;
    return false;
  };
  const char *home = getenv("HOME");
  const std::string vr = FindSteamVr(!steam.empty() ? steam : std::string(home ? home : "") + "/.steam/root");
  std::error_code ec;
  if (vr.empty()) return fail("SteamVR isn't installed");
  if (!fs::exists(fs::path(vr) / kBin / kDriver, ec)) return fail("SteamVR has no base station driver");
  if (!fs::exists(shim, ec)) return fail("no " + shim);
  // Made apart and put in place at once: something may be about to load it.
  const fs::path next = Folder() + ".new", old = Folder() + ".old";
  fs::remove_all(next, ec), fs::remove_all(old, ec);
  const fs::path real(vr);
  if (!Links(real, next, {"drivers"}, ec) || !Links(real / "drivers", next / "drivers", {"lighthouse"}, ec) ||
      !Links(real / "drivers/lighthouse", next / "drivers/lighthouse", {"bin"}, ec) ||
      !Links(real / "drivers/lighthouse/bin", next / "drivers/lighthouse/bin", {"linux64"}, ec) ||
      !Links(real / kBin, next / kBin, {kDriver}, ec))
    return fail("can't make " + next.string() + ": " + ec.message());
  fs::create_symlink(real / kBin / kDriver, next / kBin / kReal, ec);
  if (!ec) fs::create_symlink(shim, next / kBin / kDriver, ec);
  if (ec) return fail("can't make " + next.string() + ": " + ec.message());
  if (fs::exists(Folder(), ec)) fs::rename(Folder(), old, ec);
  fs::rename(next, Folder(), ec);
  if (ec) return fail("can't make " + Folder() + ": " + ec.message());
  fs::remove_all(old, ec);  // (links: what they lead to stays)

  const fs::path conf = fs::path(config_dir) / "environment.d/60-lhsync.conf";
  const std::string text = "# LHSync: Monado and WiVRn load the base station driver through it\nSTEAMVR_PATH=" + Folder() + "\n";
  std::stringstream now;
  now << std::ifstream(conf).rdbuf();
  if (now.str() == text) return true;
  fs::create_directories(conf.parent_path(), ec);
  std::ofstream f(conf, std::ios::trunc);
  f << text;
  f.close();
  return f ? true : fail("can't write " + conf.string());
}

bool DriverLink::Disable(std::string *error) const {
  std::error_code ec;
  const fs::path conf = fs::path(config_dir) / "environment.d/60-lhsync.conf";
  fs::remove(conf, ec);
  if (ec) {
    if (error) *error = "can't remove " + conf.string() + ": " + ec.message();
    return false;
  }
  const fs::path bin = fs::path(Folder()) / kBin;
  if (!fs::is_symlink(bin / kReal, ec)) return true;
  const fs::path real = fs::read_symlink(bin / kReal, ec), next = bin / (std::string(kDriver) + ".new");
  if (!ec) fs::remove(next, ec);
  if (!ec) fs::create_symlink(real, next, ec);
  if (!ec) fs::rename(next, bin / kDriver, ec);  // (the folder always has a driver file)
  if (!ec) fs::remove(bin / kReal, ec);
  if (ec && error) *error = ec.message();
  return !ec;
}

}  // namespace platform
}  // namespace lhsync
