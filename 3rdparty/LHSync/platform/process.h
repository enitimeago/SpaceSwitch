// Processes: own pid, liveness, detached start, waiting for an exit, opening a folder or URL.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace lhsync {
namespace platform {

using Pid = int64_t;

Pid CurrentPid();

// true while a process with this pid exists and has not exited. Linux: a zombie counts as exited.
bool ProcessAlive(Pid pid);

// true while a process with this image name runs.
bool ProcessRunning(const std::string &image_name);

// Starts exe with args (args exclude the program name) in working_dir ("" .
bool StartDetached(const std::string &exe, const std::vector<std::string> &args, const std::string &working_dir,
                   Pid *pid = nullptr, std::string *error = nullptr);

// Blocks until the process exits or timeout_s passes (negative: no limit). true: the process has exited.
bool WaitProcessExit(Pid pid, double timeout_s);

// Opens a folder, file or URL with the system's handler: Windows ShellExecuteW "open"; Linux xdg-open, detached.
bool OpenWithSystem(const std::string &path_or_url);

// Windows command line of exe and args, quoted for CommandLineToArgvW and the C runtime.
std::string QuoteCommandLine(const std::string &exe, const std::vector<std::string> &args);

}  // namespace platform
}  // namespace lhsync
