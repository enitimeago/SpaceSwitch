// state.json of one headset: <data folder>/headsets/<model>-<id>/state.json.
#pragma once
#include <map>
#include <string>

#include "core/math/vec.h"
#include "core/solve/alignment.h"

namespace lhsync {

struct HeadsetState {
  std::map<std::string, V3> stations;
  Alignment alignment{};
  std::map<std::string, double> pose_delay_s;
};

// "<model>-<id>": the first 32 characters of model with every run of other characters than letters and digits as one
// '-', no '-' at either end; "headset" when that is empty.
std::string HeadsetKey(const std::string &model, const std::string &id);

// <data_dir>/headsets/<key>/state.json; "" when data_dir is "".
std::string HeadsetStatePath(const std::string &data_dir, const std::string &key);

enum class StateLoad { Ok, Missing, Invalid };

// Reads path into out (empty on Missing and Invalid).
StateLoad LoadHeadsetState(const std::string &path, HeadsetState &out, int *error_line);

// The text SaveHeadsetState writes.
std::string HeadsetStateText(const HeadsetState &s);

// Creates the folder of path and writes path through <path>.tmp.
bool SaveHeadsetState(const std::string &path, const HeadsetState &s, bool rename_invalid);

}  // namespace lhsync
