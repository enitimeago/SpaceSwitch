#include <time.h>

#include <cerrno>
#include <ctime>

#include "platform/clock.h"

namespace lhsync {
namespace platform {

double MonotonicSeconds() {
  timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
}

int64_t MonotonicNanoseconds() {
  timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (int64_t)ts.tv_sec * 1000000000LL + (int64_t)ts.tv_nsec;
}

int64_t WallSeconds() { return (int64_t)::time(nullptr); }

std::string WallTimeForFileName() {
  time_t t = ::time(nullptr);
  tm lt{};
  localtime_r(&t, &lt);
  char b[32];
  strftime(b, sizeof b, "%Y%m%d-%H%M%S", &lt);
  return b;
}

void SleepMs(int ms) {
  if (ms <= 0) return;
  timespec ts{ms / 1000, (long)(ms % 1000) * 1000000L};
  while (nanosleep(&ts, &ts) != 0 && errno == EINTR) {
  }
}

}  // namespace platform
}  // namespace lhsync
