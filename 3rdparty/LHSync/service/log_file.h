// Log file: lhsync.log in the data folder, one line per event ("YYYY-MM-DD HH:MM:SS <event text>", local time).
#pragma once
#include <fstream>
#include <mutex>
#include <string>

namespace lhsync {

class LogFile {
 public:
  explicit LogFile(size_t max_bytes = 2u << 20) : max_(max_bytes) {}
  ~LogFile();  // Close()
  LogFile(const LogFile &) = delete;
  LogFile &operator=(const LogFile &) = delete;

  // Opens <dir>/lhsync.log for appending; rotates it first when it holds max_bytes or more.
  bool Open(const std::string &dir);
  void Close();
  // One line with the local time in front. Any thread.
  void Write(const std::string &text);
  std::string path() const { return path_; }

 private:
  size_t max_;
  std::mutex m_;
  std::ofstream f_;
  std::string path_;
  size_t size_ = 0;

  void RotateLocked();
};

// Local wall time "YYYY-MM-DD HH:MM:SS".
std::string LocalTimeText();

}  // namespace lhsync
