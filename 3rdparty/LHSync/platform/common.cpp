// Parts of platform/ that make no OS call: address text, path text, command-line quoting.
#include <cctype>
#include <cstdio>
#include <string>
#include <vector>

#include "core/util/json.h"
#include "platform/endpoint.h"
#include "platform/net.h"
#include "platform/paths.h"
#include "platform/process.h"

namespace lhsync {
namespace platform {

std::string Ipv4ToString(uint32_t a) {
  char b[16];
  snprintf(b, sizeof b, "%u.%u.%u.%u", (a >> 24) & 255u, (a >> 16) & 255u, (a >> 8) & 255u, a & 255u);
  return b;
}

bool ParseIpv4(const std::string &text, uint32_t &addr) {
  uint32_t out = 0;
  size_t i = 0;
  for (int part = 0; part < 4; part++) {
    if (part > 0) {
      if (i >= text.size() || text[i] != '.') return false;
      i++;
    }
    size_t start = i;
    uint32_t v = 0;
    while (i < text.size() && isdigit((unsigned char)text[i]) && i - start < 3) v = v * 10 + (uint32_t)(text[i++] - '0');
    if (i == start || v > 255) return false;
    out = out << 8 | v;
  }
  if (i != text.size()) return false;
  addr = out;
  return true;
}

bool IsPrivateIpv4(uint32_t a) {
  uint32_t b0 = a >> 24, b1 = (a >> 16) & 255u;
  if (a == 0 || a == kIpv4Broadcast) return true;
  if (b0 == 10 || b0 == 127) return true;
  if (b0 == 172 && b1 >= 16 && b1 <= 31) return true;
  if (b0 == 192 && b1 == 168) return true;
  if (b0 == 169 && b1 == 254) return true;
  return false;
}

std::string LogAddress(uint32_t addr) { return IsPrivateIpv4(addr) ? Ipv4ToString(addr) : "<public>"; }

std::string LogAddress(const std::string &text) {
  uint32_t a;
  if (!ParseIpv4(text, a)) return "<host>";
  return LogAddress(a);
}

std::string SteamVrConfigDirFromVrPaths(const std::string &json_text) {
  JVal root;
  if (!JParse(json_text, root)) return std::string();
  const JVal *c = root.get("config");
  if (!c || c->t != JVal::Arr || c->a.empty() || c->a[0].t != JVal::Str) return std::string();
  return c->a[0].s;
}

namespace {

#ifdef _WIN32
std::string Canon(const std::string &s) {
  std::string o = s;
  for (auto &c : o) {
    if (c == '/') c = '\\';
    c = (char)tolower((unsigned char)c);
  }
  return o;
}
bool IsSep(char c) { return c == '\\' || c == '/'; }
#else
std::string Canon(const std::string &s) { return s; }
bool IsSep(char c) { return c == '/'; }
#endif

// Removes trailing separators (not the only character).
std::string Strip(const std::string &s) {
  std::string o = s;
  while (o.size() > 1 && IsSep(o.back())) o.pop_back();
  return o;
}

// true when path equals prefix or continues it after a separator; *rest is the remainder from that separator on.
bool HasDirPrefix(const std::string &path, const std::string &prefix_in, std::string *rest) {
  std::string prefix = Strip(prefix_in);
  if (prefix.empty()) return false;
  if (path.size() < prefix.size()) return false;
  if (Canon(path.substr(0, prefix.size())) != Canon(prefix)) return false;
  if (path.size() > prefix.size() && !IsSep(path[prefix.size()])) return false;
  *rest = path.substr(prefix.size());
  return true;
}

}  // namespace

std::string LogPathWith(const std::string &path, const std::string &data_dir, const std::string &local_app_data,
                        const std::string &home, const std::string &account) {
  std::string out, rest;
  if (HasDirPrefix(path, data_dir, &rest)) {
    out = DataDirLogName() + rest;
#ifdef _WIN32
  } else if (HasDirPrefix(path, local_app_data, &rest)) {
    out = "%LOCALAPPDATA%" + rest;
  } else if (HasDirPrefix(path, home, &rest)) {
    out = "%USERPROFILE%" + rest;
#else
  } else if (HasDirPrefix(path, home, &rest)) {
    (void)local_app_data;
    out = "~" + rest;
#endif
  } else {
    out = path;
  }
#ifdef _WIN32
  for (char &c : out)
    if (c == '/') c = '\\';
#endif
  if (account.empty()) return out;
  std::string res, comp;
  std::string want = Canon(account);
  auto flush = [&]() {
    res += (!comp.empty() && Canon(comp) == want) ? std::string("<user>") : comp;
    comp.clear();
  };
  for (char c : out) {
    if (IsSep(c)) {
      flush();
      res += c;
    } else {
      comp += c;
    }
  }
  flush();
  return res;
}

std::string QuoteCommandLine(const std::string &exe, const std::vector<std::string> &args) {
  // Rules of CommandLineToArgvW: backslashes are literal unless they precede a quote; 2n backslashes and a quote give n
  // backslashes and end or start a quoted part, 2n+1 backslashes and a quote give n backslashes and a quote.
  auto quote = [](const std::string &a) {
    if (!a.empty() && a.find_first_of(" \t\n\v\"") == std::string::npos) return a;
    std::string o = "\"";
    size_t bs = 0;
    for (char c : a) {
      if (c == '\\') {
        bs++;
        continue;
      }
      if (c == '"') {
        o.append(bs * 2 + 1, '\\');
        o += '"';
      } else {
        o.append(bs, '\\');
        o += c;
      }
      bs = 0;
    }
    o.append(bs * 2, '\\');
    o += '"';
    return o;
  };
  std::string cmd = "\"" + exe + "\"";
  for (auto &a : args) cmd += " " + quote(a);
  return cmd;
}

}  // namespace platform
}  // namespace lhsync
