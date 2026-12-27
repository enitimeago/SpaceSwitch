// Replay of the gravity windows (W lines) of a recording through GravityFilter.
#pragma once
#include <functional>
#include <string>

namespace lhsync {

// Reads the next line without its line break into line; false at the end of the input.
using LineReader = std::function<bool(std::string &line)>;
// Writes one line; the line holds no line break.
using LineWriter = std::function<void(const std::string &line)>;

struct GravityReplayCounts {
  long long windows = 0;    // W lines read
  long long malformed = 0;  // W lines that failed to parse
  long long fits = 0;       // I gravity lines written
};

GravityReplayCounts ReplayGravity(const LineReader &read, const LineWriter &write);

}  // namespace lhsync
