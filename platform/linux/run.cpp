#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cerrno>
#include <cstdlib>
#include <cstring>

#include "platform/clock.h"
#include "platform/linux/fd.h"
#include "platform/process.h"
#include "platform/run.h"

extern char **environ;

namespace lhsync {
namespace platform {

RunResult RunProcess(const std::string &exe, const std::vector<std::string> &args, double timeout_s,
                     size_t max_output) {
  RunResult r;
  int fds[2];
  if (pipe2(fds, O_CLOEXEC) != 0) {
    r.error = std::string("pipe failed (") + strerror(errno) + ")";
    return r;
  }
  std::vector<std::string> store;
  store.push_back(exe);
  for (auto &a : args) store.push_back(a);
  std::vector<char *> argv;
  for (auto &s : store) argv.push_back(&s[0]);
  argv.push_back(nullptr);

  posix_spawn_file_actions_t fa;
  posix_spawn_file_actions_init(&fa);
  posix_spawn_file_actions_addopen(&fa, 0, "/dev/null", O_RDONLY, 0);
  posix_spawn_file_actions_adddup2(&fa, fds[1], 1);
  posix_spawn_file_actions_adddup2(&fa, fds[1], 2);
  posix_spawnattr_t attr;
  posix_spawnattr_init(&attr);
  posix_spawnattr_setflags(&attr, POSIX_SPAWN_SETPGROUP | POSIX_SPAWN_SETSIGMASK | POSIX_SPAWN_SETSIGDEF);
  posix_spawnattr_setpgroup(&attr, 0);
  sigset_t none, all;
  sigemptyset(&none);
  sigfillset(&all);
  posix_spawnattr_setsigmask(&attr, &none);
  posix_spawnattr_setsigdefault(&attr, &all);

  pid_t pid = 0;
  bool search = exe.find('/') == std::string::npos;
  int rc = search ? posix_spawnp(&pid, exe.c_str(), &fa, &attr, argv.data(), environ)
                  : posix_spawn(&pid, exe.c_str(), &fa, &attr, argv.data(), environ);
  posix_spawn_file_actions_destroy(&fa);
  posix_spawnattr_destroy(&attr);
  close(fds[1]);
  if (rc != 0) {
    close(fds[0]);
    r.error = std::string("posix_spawn failed (") + strerror(rc) + ")";
    return r;
  }
  r.started = true;
  lnx::SetNonBlocking(fds[0]);

  double end = MonotonicSeconds() + timeout_s;
  bool open = true;
  int status = 0;
  bool exited = false;
  while (true) {
    if (!exited) {
      pid_t w = waitpid(pid, &status, WNOHANG);
      if (w == pid) exited = true;
    }
    double left = timeout_s < 0 ? 0.05 : end - MonotonicSeconds();
    if (!exited && timeout_s >= 0 && left <= 0) {
      kill(-pid, SIGKILL);
      kill(pid, SIGKILL);
      waitpid(pid, &status, 0);
      r.timed_out = true;
      break;
    }
    if (!open) {
      if (exited) break;
      SleepMs(10);
      continue;
    }
    pollfd p{fds[0], POLLIN, 0};
    int pr = poll(&p, 1, exited ? 200 : 20);
    if (pr > 0) {
      char buf[4096];
      ssize_t n = read(fds[0], buf, sizeof buf);
      if (n > 0) {
        size_t room = r.output.size() < max_output ? max_output - r.output.size() : 0;
        r.output.append(buf, (size_t)n < room ? (size_t)n : room);
      } else if (n == 0 || (errno != EAGAIN && errno != EINTR)) {
        open = false;
      }
    } else if (pr == 0 && exited) {
      // The child exited and a grandchild may hold the pipe: the output read so far is kept.
      break;
    }
  }
  close(fds[0]);
  if (!r.timed_out && WIFEXITED(status)) r.exit_code = WEXITSTATUS(status);
  return r;
}

bool StartConsoleScript(const std::string &script, const std::string &working_dir, std::string *error) {
  // The script changes to its folder itself: a terminal may start in another one (wezterm: the home folder).
  std::string dir = "'";
  for (char ch : working_dir) dir += ch == '\'' ? std::string("'\\''") : std::string(1, ch);
  dir += "'";
  const std::string body = (working_dir.empty() ? std::string() : "cd " + dir + " && ") + script + "; read -r _";
  struct Term {
    const char *name;
    std::vector<std::string> args;
  };
  const Term terms[] = {
      {"x-terminal-emulator", {"-e", "sh", "-c", body}},
      {"gnome-terminal", {"--", "sh", "-c", body}},
      {"konsole", {"-e", "sh", "-c", body}},
      {"ptyxis", {"--", "sh", "-c", body}},
      {"xfce4-terminal", {"-x", "sh", "-c", body}},
      {"kitty", {"sh", "-c", body}},
      {"alacritty", {"-e", "sh", "-c", body}},
      {"foot", {"sh", "-c", body}},
      {"ghostty", {"-e", "sh", "-c", body}},
      {"wezterm", {"start", "--", "sh", "-c", body}},
      {"xterm", {"-e", "sh", "-c", body}},
  };
  for (const Term &t : terms) {
    std::string exe = FindInPath(t.name);
    if (exe.empty()) continue;
    return StartDetached(exe, t.args, working_dir, nullptr, error);
  }
  if (error) *error = "no known terminal program: install konsole, gnome-terminal or xterm";
  return false;
}

std::string FindInPath(const std::string &name) {
  if (name.find('/') != std::string::npos) return access(name.c_str(), X_OK) == 0 ? name : std::string();
  const char *path = getenv("PATH");
  if (!path) return std::string();
  std::string p = path;
  size_t start = 0;
  while (start <= p.size()) {
    size_t e = p.find(':', start);
    if (e == std::string::npos) e = p.size();
    std::string dir = p.substr(start, e - start);
    start = e + 1;
    if (dir.empty()) continue;
    std::string full = dir + "/" + name;
    struct stat st;
    if (stat(full.c_str(), &st) == 0 && S_ISREG(st.st_mode) && access(full.c_str(), X_OK) == 0) return full;
  }
  return std::string();
}

}  // namespace platform
}  // namespace lhsync
