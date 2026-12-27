#include <dirent.h>
#include <signal.h>
#include <spawn.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cerrno>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>
#include <thread>
#include <vector>

#include "platform/clock.h"
#include "platform/process.h"

extern char **environ;

namespace lhsync {
namespace platform {

namespace {

// Process state letter from /proc/<pid>/stat; 0 when unreadable.
char ProcState(Pid pid) {
  std::ifstream f("/proc/" + std::to_string((long long)pid) + "/stat");
  if (!f) return 0;
  std::string s((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
  size_t e = s.rfind(')');
  if (e == std::string::npos || e + 2 >= s.size()) return 0;
  return s[e + 2];
}

bool Spawn(const std::string &exe, const std::vector<std::string> &args, const std::string &working_dir, bool search,
           Pid *pid, std::string *error) {
  std::vector<std::string> store;
  store.push_back(exe);
  for (auto &a : args) store.push_back(a);
  std::vector<char *> argv;
  for (auto &s : store) argv.push_back(&s[0]);
  argv.push_back(nullptr);

  posix_spawnattr_t attr;
  posix_spawnattr_init(&attr);
  posix_spawnattr_setflags(&attr, POSIX_SPAWN_SETSID | POSIX_SPAWN_SETSIGMASK | POSIX_SPAWN_SETSIGDEF);
  sigset_t none, all;
  sigemptyset(&none);
  sigfillset(&all);
  posix_spawnattr_setsigmask(&attr, &none);
  posix_spawnattr_setsigdefault(&attr, &all);

  std::string dir = working_dir;
  if (dir.empty() && !search) {
    size_t s = exe.find_last_of('/');
    if (s != std::string::npos) dir = s == 0 ? "/" : exe.substr(0, s);
  }
  posix_spawn_file_actions_t fa;
  posix_spawn_file_actions_init(&fa);
  if (!dir.empty()) posix_spawn_file_actions_addchdir_np(&fa, dir.c_str());
  pid_t child = 0;
  int rc = search ? posix_spawnp(&child, exe.c_str(), &fa, &attr, argv.data(), environ)
                  : posix_spawn(&child, exe.c_str(), &fa, &attr, argv.data(), environ);
  posix_spawn_file_actions_destroy(&fa);
  posix_spawnattr_destroy(&attr);
  if (rc != 0) {
    if (error) *error = std::string("posix_spawn failed (") + strerror(rc) + ")";
    return false;
  }
  if (pid) *pid = (Pid)child;
  // A detached thread collects the child's exit status.
  std::thread([child] {
    int status;
    while (waitpid(child, &status, 0) < 0 && errno == EINTR) {
    }
  }).detach();
  return true;
}

}  // namespace

Pid CurrentPid() { return (Pid)getpid(); }

bool ProcessAlive(Pid pid) {
  if (pid <= 0) return false;
  if (kill((pid_t)pid, 0) != 0 && errno != EPERM) return false;
  char st = ProcState(pid);
  return st != 'Z' && st != 'X';
}

bool ProcessRunning(const std::string &image_name) {
  if (image_name.empty()) return false;
  std::string want = image_name.substr(0, 15);
  DIR *d = opendir("/proc");
  if (!d) return false;
  bool found = false;
  while (dirent *e = readdir(d)) {
    const char *n = e->d_name;
    if (*n < '0' || *n > '9') continue;
    std::ifstream f(std::string("/proc/") + n + "/comm");
    std::string comm;
    if (f && std::getline(f, comm) && comm == want) {
      found = true;
      break;
    }
  }
  closedir(d);
  return found;
}

bool StartDetached(const std::string &exe, const std::vector<std::string> &args, const std::string &working_dir,
                   Pid *pid, std::string *error) {
  return Spawn(exe, args, working_dir, false, pid, error);
}

bool WaitProcessExit(Pid pid, double timeout_s) {
  double end = MonotonicSeconds() + timeout_s;
  while (ProcessAlive(pid)) {
    if (timeout_s >= 0 && MonotonicSeconds() >= end) return false;
    SleepMs(20);
  }
  return true;
}

bool OpenWithSystem(const std::string &path_or_url) {
  return Spawn("xdg-open", {path_or_url}, std::string(), true, nullptr, nullptr);
}

}  // namespace platform
}  // namespace lhsync
