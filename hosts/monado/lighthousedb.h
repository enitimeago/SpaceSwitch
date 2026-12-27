// SteamVR's lighthousedb.json: the base stations the lighthouse driver learned, in raw lighthouse space.
#pragma once
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "core/room/station.h"

namespace lhsync {
namespace monado {

// false: the text is not JSON (*error).
bool ParseLighthouseDb(const std::string &text, std::vector<StationPose> *out, std::string *error = nullptr,
                       bool *level = nullptr);  // level: its room has the tilt Valve's driver measured

// SteamVR's config folder (platform::SteamVrConfigDir) + "/lighthouse/lighthousedb.json"; without that folder
// $HOME/.local/share/Steam/config/lighthouse/lighthousedb.json.
std::string DefaultLighthouseDbPath();

// The file at a path, read again when it changes.
class LighthouseDbFile {
 public:
  static constexpr double kCheckEveryS = 2;  // s between modification checks

  explicit LighthouseDbFile(std::string path) : path_(std::move(path)) {}

  // Checks the file's modification time and size at most every kCheckEveryS (now: s); reads and parses it when either
  // changed.
  bool Read(double now, std::vector<StationPose> *stations);

  const std::string &path() const { return path_; }
  bool level() const { return level_; }
  int parses() const { return parses_; }  // reads that parsed
  int failures() const { return failures_; }

 private:
  std::string path_;
  double next_check_ = -1e300;
  bool seen_ = false;
  int64_t mtime_ns_ = 0;
  int64_t size_ = -1;
  std::vector<StationPose> stations_;
  bool level_ = false;
  int parses_ = 0, failures_ = 0;
};

}  // namespace monado
}  // namespace lhsync
