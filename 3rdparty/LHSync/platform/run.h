// A child process with captured output and a time limit.
#pragma once
#include <cstddef>
#include <string>
#include <vector>

namespace lhsync {
namespace platform {

struct RunResult {
  bool started = false;    // the process was created
  bool timed_out = false;  // the time limit passed; the process was terminated
  int exit_code = -1;      // exit code; -1 when not started or terminated
  std::string output;      // standard output and standard error, in arrival order, at most max_output bytes
  std::string error;       // reason when not started
};

// Runs exe with args (args exclude the program name), no window, standard input empty.
RunResult RunProcess(const std::string &exe, const std::vector<std::string> &args, double timeout_s,
                     size_t max_output = 1 << 20);

// Opens a new console window that runs a shell script in working_dir and stays open until a key is pressed.
bool StartConsoleScript(const std::string &script, const std::string &working_dir, std::string *error = nullptr);

// Path of a program found in the folders of PATH; "" when none holds it.
std::string FindInPath(const std::string &name);

}  // namespace platform
}  // namespace lhsync
