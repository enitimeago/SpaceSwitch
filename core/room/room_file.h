// room.json: the reference frame pinned to lighthouse space by an anchor station, its level, and the stations' places.
#pragma once
#include <map>
#include <string>
#include <utility>

#include "core/math/mat.h"
#include "core/math/vec.h"

namespace lhsync {

struct RoomFile {
  enum class LoadResult { Ok, Missing, Invalid };
  struct Place {
    double d = 0, h = 0, sd_d = 1, sd_h = 1;  // m
  };

  bool loaded = false;  // a reference frame is set
  std::string origin, room;
  std::string anchor;
  V3 anchor_p;
  M3 anchor_R;
  M3 level;
  int level_n = 0;
  std::map<std::string, std::pair<V3, M3>> ref;
  std::map<std::string, Place> place;

  // Reads path. Invalid: the file does not parse or lacks anchor, anchor_p (3 numbers) or anchor_q; *error_line is then
  // the line where reading stopped (1 when the JSON parses).
  LoadResult Load(const std::string &path, int *error_line = nullptr);
  // Writes path atomically; false for an empty path. After an Invalid load, the invalid file is first renamed to <path>.invalid.
  bool Save(const std::string &path);
  // The JSON text Save writes.
  std::string Text() const;

 private:
  bool invalid_ = false;
};

}  // namespace lhsync
