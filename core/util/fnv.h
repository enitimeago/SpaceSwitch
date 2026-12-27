// 64-bit FNV-1a hash over bytes, numbers and strings.
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>

namespace lhsync {

class Fnv64 {
 public:
  Fnv64 &Bytes(const void *p, size_t n) {
    const unsigned char *b = static_cast<const unsigned char *>(p);
    for (size_t i = 0; i < n; i++) {
      h_ ^= b[i];
      h_ *= 1099511628211ull;
    }
    return *this;
  }
  // The 8 bytes of v in memory order.
  Fnv64 &Num(double v) { return Bytes(&v, sizeof v); }
  // v as a 64-bit integer, 8 bytes in memory order.
  Fnv64 &Int(int64_t v) { return Bytes(&v, sizeof v); }
  // The bytes of s and a terminating 0 byte.
  Fnv64 &Str(const std::string &s) { return Bytes(s.c_str(), s.size() + 1); }
  uint64_t value() const { return h_; }

 private:
  uint64_t h_ = 14695981039346656037ull;
};

}  // namespace lhsync
