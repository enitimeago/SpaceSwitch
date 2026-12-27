// File-descriptor helpers. Internal to platform/linux.
#pragma once
#include <fcntl.h>
#include <poll.h>
#include <unistd.h>

#include <cerrno>
#include <cstring>
#include <string>

#include "platform/clock.h"

namespace lhsync {
namespace platform {
namespace lnx {

inline void SetNonBlocking(int fd) {
  int fl = fcntl(fd, F_GETFL, 0);
  if (fl >= 0) fcntl(fd, F_SETFL, fl | O_NONBLOCK);
}

// poll() timeout in ms for timeout_s seconds; negative waits without limit.
inline int PollMs(double timeout_s) {
  if (timeout_s < 0) return -1;
  double ms = timeout_s * 1000.0;
  if (ms > 2.0e9) return 2000000000;
  return (int)(ms + 0.5);
}

// 1 ready, 0 timeout, -1 error or hang-up without readable data. events: POLLIN or POLLOUT.
inline int WaitFd(int fd, short events, double timeout_s) {
  double end = MonotonicSeconds() + timeout_s;
  for (;;) {
    pollfd p{fd, events, 0};
    double left = timeout_s < 0 ? -1 : end - MonotonicSeconds();
    if (timeout_s >= 0 && left < 0) left = 0;
    int r = poll(&p, 1, PollMs(left));
    if (r < 0) {
      if (errno == EINTR) continue;
      return -1;
    }
    if (r == 0) return 0;
    if (p.revents & events) return 1;
    if (p.revents & (POLLERR | POLLHUP | POLLNVAL)) return events == POLLIN && (p.revents & POLLHUP) ? 1 : -1;
    return 0;
  }
}

inline void SetError(std::string *error, const char *what) {
  if (error) *error = std::string(what) + " failed (" + strerror(errno) + ")";
}

inline void CloseFd(int &fd) {
  if (fd >= 0) close(fd);
  fd = -1;
}

}  // namespace lnx
}  // namespace platform
}  // namespace lhsync
