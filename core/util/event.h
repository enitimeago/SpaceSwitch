// Events: a code ("<component>.<event>") with key=value fields, and the formatter of their text.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "core/util/strings.h"

namespace lhsync {

struct Field {
  const char *key;
  std::string value;
};

struct Event {
  double t;          // s, clock of the source
  const char *code;  // "<component>.<event>"
  std::vector<Field> fields;
};

class EventSink {
 public:
  virtual ~EventSink() = default;
  virtual void OnEvent(const Event &e) = 0;
};

// Field with a number printed with `decimals` digits after the point.
inline Field FNum(const char *key, double v, int decimals) { return {key, Fmt("%.*f", decimals, v)}; }
inline Field FInt(const char *key, int64_t v) { return {key, Fmt("%lld", (long long)v)}; }
inline Field FBool(const char *key, bool v) { return {key, v ? "true" : "false"}; }
inline Field FStr(const char *key, const std::string &v) { return {key, v}; }

inline std::string FormatEventValue(const std::string &v) {
  bool quote = v.empty();
  for (char c : v)
    if (c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '"' || c == '=') quote = true;
  if (!quote) return v;
  std::string out = "\"";
  for (char c : v) {
    if (c == '"' || c == '\\') { out += '\\'; out += c; }
    else if (c == '\n') out += "\\n";
    else if (c == '\r') out += "\\r";
    else out += c;
  }
  out += '"';
  return out;
}

inline std::string FormatEvent(const Event &e) {
  std::string s = e.code ? e.code : "";
  for (const Field &f : e.fields) {
    s += ' ';
    s += f.key ? f.key : "";
    s += '=';
    s += FormatEventValue(f.value);
  }
  return s;
}

}  // namespace lhsync
