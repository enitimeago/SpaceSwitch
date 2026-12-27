// AppLauncher: starts the app next to the driver library (Windows: LHSync.exe, without a console window; Linux: lhsync,
// in a session of its own) with --server <pid of this process>.
#pragma once
#include <atomic>
#include <string>

namespace lhsync {

class AppLauncher {
 public:
  enum class Result { Started, Running, Missing, Failed, Done };

  // Result::Done: a start was tried before in this session.
  Result Start(std::string *detail = nullptr);

  static const char *ResultName(Result r);  // "started", "running", "missing", "failed", "done"

 private:
  std::atomic<bool> tried_{false};
};

// true while the app's instance name is held.
bool AppRunning();

}  // namespace lhsync
