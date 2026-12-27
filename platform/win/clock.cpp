#include <windows.h>

#include <ctime>

#include "platform/clock.h"

namespace lhsync {
namespace platform {

namespace {
LARGE_INTEGER Frequency() {
  static LARGE_INTEGER f = [] {
    LARGE_INTEGER v;
    QueryPerformanceFrequency(&v);
    return v;
  }();
  return f;
}
}  // namespace

double MonotonicSeconds() {
  LARGE_INTEGER f = Frequency(), c;
  QueryPerformanceCounter(&c);
  return (double)(c.QuadPart / f.QuadPart) + (double)(c.QuadPart % f.QuadPart) / (double)f.QuadPart;
}

int64_t MonotonicNanoseconds() {
  LARGE_INTEGER f = Frequency(), c;
  QueryPerformanceCounter(&c);
  int64_t sec = c.QuadPart / f.QuadPart, rem = c.QuadPart % f.QuadPart;
  return sec * 1000000000LL + rem * 1000000000LL / f.QuadPart;
}

int64_t WallSeconds() { return (int64_t)time(nullptr); }

std::string WallTimeForFileName() {
  time_t t = time(nullptr);
  tm lt{};
  localtime_s(&lt, &t);
  char b[32];
  strftime(b, sizeof b, "%Y%m%d-%H%M%S", &lt);
  return b;
}

void SleepMs(int ms) { Sleep(ms < 0 ? 0 : (DWORD)ms); }

}  // namespace platform
}  // namespace lhsync
