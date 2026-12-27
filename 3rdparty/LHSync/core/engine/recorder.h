// Recorder: recording format 2.
#pragma once
#include <cstddef>
#include <memory>
#include <string>

namespace lhsync {

class Recorder {
 public:
  explicit Recorder(double keep_s = 600, size_t max_bytes = 64u << 20);
  ~Recorder();  // Close()
  Recorder(const Recorder &) = delete;
  Recorder &operator=(const Recorder &) = delete;

  // The content of the M line: one JSON object. Written at Open, at each change while a file is open, and by Dump.
  void SetMeta(double t, const std::string &json);
  // The rig as an lhsync_rig document (core/rig/rig.h, WriteLhsyncRig).
  void SetRig(double t, const std::string &lhsync_rig);
  // One input line without its time: "P ...", "F ...". t: s, service clock; written as integer nanoseconds.
  void Write(double t, const std::string &line);
  // A line that sets a state of the engine ("X gravity ...", "X pause ...", "S ..."), key: the state's name. Written as
  // Write does; besides, a dump starts with each state as it was before its first kept line, and a file Open starts
  // with each state as it is, so a replay starts in the engine's state.
  void WriteState(double t, const std::string &key, const std::string &line);

  // Starts a file. false: *error holds the reason.
  bool Open(const std::string &path, std::string *error);
  void Close();
  bool recording() const;
  std::string path() const;  // "" when no file is open

  // Writes the kept lines to a new file. false: *error holds the reason.
  bool Dump(const std::string &path, std::string *error) const;

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace lhsync
