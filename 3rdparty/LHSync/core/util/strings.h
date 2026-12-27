// String formatting and small string helpers.
#pragma once
#include <algorithm>
#include <cctype>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace lhsync {

#if defined(__GNUC__) || defined(__clang__)
#define LHSYNC_PRINTF(fmt_index, args_index) __attribute__((format(printf, fmt_index, args_index)))
#else
#define LHSYNC_PRINTF(fmt_index, args_index)
#endif

// vsnprintf into a std::string of any length. An encoding error gives "".
inline std::string VFmt(const char *fmt, va_list ap) {
  char buf[1024];
  va_list copy;
  va_copy(copy, ap);
  int n = vsnprintf(buf, sizeof buf, fmt, copy);
  va_end(copy);
  if (n < 0) return std::string();
  if ((size_t)n < sizeof buf) return std::string(buf, (size_t)n);
  std::string out((size_t)n + 1, '\0');
  vsnprintf(&out[0], out.size(), fmt, ap);
  out.resize((size_t)n);
  return out;
}

// printf-style formatting into a std::string of any length.
inline std::string Fmt(const char *fmt, ...) LHSYNC_PRINTF(1, 2);
inline std::string Fmt(const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  std::string s = VFmt(fmt, ap);
  va_end(ap);
  return s;
}

inline bool StartsWith(const std::string &s, const std::string &prefix) {
  return s.size() >= prefix.size() && s.compare(0, prefix.size(), prefix) == 0;
}

// s without leading and trailing spaces, tabs, CR and LF.
inline std::string Trim(const std::string &s) {
  const char *ws = " \t\r\n";
  size_t b = s.find_first_not_of(ws);
  if (b == std::string::npos) return std::string();
  size_t e = s.find_last_not_of(ws);
  return s.substr(b, e - b + 1);
}

// Parts of s between the separators sep; n separators give n + 1 parts.
inline std::vector<std::string> Split(const std::string &s, char sep) {
  std::vector<std::string> out;
  size_t b = 0;
  for (;;) {
    size_t e = s.find(sep, b);
    if (e == std::string::npos) {
      out.push_back(s.substr(b));
      return out;
    }
    out.push_back(s.substr(b, e - b));
    b = e + 1;
  }
}

// The ASCII letters and digits of s in lower case; every other byte dropped.
inline std::string AlnumLower(const std::string &s) {
  std::string out;
  for (char c : s)
    if (isalnum((unsigned char)c)) out += (char)tolower((unsigned char)c);
  return out;
}

// a < b for dotted version numbers ("2.0.0").
inline bool VersionLess(const std::string &a, const std::string &b) {
  std::vector<std::string> x = Split(a, '.'), y = Split(b, '.');
  for (size_t i = 0; i < std::max(x.size(), y.size()); i++) {
    long u = i < x.size() ? strtol(x[i].c_str(), nullptr, 10) : 0;
    long v = i < y.size() ? strtol(y[i].c_str(), nullptr, 10) : 0;
    if (u != v) return u < v;
  }
  return false;
}

// dir and name joined by '/'; no separator added when dir is empty or ends in '/' or '\'.
inline std::string JoinPath(const std::string &dir, const std::string &name) {
  if (dir.empty()) return name;
  char e = dir.back();
  return dir + ((e == '\\' || e == '/') ? "" : "/") + name;
}

}  // namespace lhsync
