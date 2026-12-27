// Device id: FNV-1a (32 bit) of a serial number as 8 lower-case hex digits.
#pragma once
#include <cstdint>
#include <string>

#include "core/util/strings.h"

namespace lhsync {

// "" for an empty serial and for "unknown".
inline std::string DeviceId(const std::string &serial) {
  if (serial.empty() || serial == "unknown") return "";
  uint32_t h = 2166136261u;  // FNV-1a offset basis
  for (unsigned char c : serial) {
    h ^= c;
    h *= 16777619u;  // FNV-1a prime
  }
  return Fmt("%08x", h);
}

}  // namespace lhsync
