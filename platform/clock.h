// Monotonic and wall clocks.
#pragma once
#include <cstdint>
#include <string>

namespace lhsync {
namespace platform {

// Monotonic time in seconds since an arbitrary start. Windows: QueryPerformanceCounter. Linux: CLOCK_MONOTONIC.
double MonotonicSeconds();

// The same clock in nanoseconds.
int64_t MonotonicNanoseconds();

// Wall time in seconds since 1970-01-01 00:00 UTC.
int64_t WallSeconds();

// Local wall time as "YYYYMMDD-HHMMSS", for file names.
std::string WallTimeForFileName();

// Blocks the calling thread for ms milliseconds.
void SleepMs(int ms);

}  // namespace platform
}  // namespace lhsync
