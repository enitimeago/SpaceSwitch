// One HTTP GET.
#pragma once
#include <string>

namespace lhsync {
namespace platform {

struct HttpResponse {
  int status = 0;     // HTTP status code; 0 when no response arrived
  std::string body;   // at most 1 MiB
  std::string error;  // reason when status is 0
};

// GET of url within timeout_s.
HttpResponse HttpGet(const std::string &url, const std::string &user_agent, const std::string &accept,
                     double timeout_s);

struct UrlParts {
  bool secure = false;
  std::string host;
  int port = 0;
  std::string path;  // starts with '/'
};
// Splits an http or https URL. false for any other text.
inline bool ParseUrl(const std::string &url, UrlParts &out) {
  UrlParts u;
  std::string rest;
  if (url.compare(0, 8, "https://") == 0) {
    u.secure = true;
    rest = url.substr(8);
  } else if (url.compare(0, 7, "http://") == 0) {
    rest = url.substr(7);
  } else {
    return false;
  }
  size_t slash = rest.find('/');
  std::string authority = rest.substr(0, slash);
  u.path = slash == std::string::npos ? "/" : rest.substr(slash);
  if (authority.empty() || authority.find('@') != std::string::npos) return false;
  size_t colon = authority.find(':');
  u.host = authority.substr(0, colon);
  u.port = u.secure ? 443 : 80;
  if (colon != std::string::npos) {
    std::string p = authority.substr(colon + 1);
    if (p.empty() || p.size() > 5) return false;
    int v = 0;
    for (char ch : p) {
      if (ch < '0' || ch > '9') return false;
      v = v * 10 + (ch - '0');
    }
    if (v <= 0 || v > 65535) return false;
    u.port = v;
  }
  if (u.host.empty()) return false;
  for (char ch : u.host)
    if (!((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == '.' || ch == '-'))
      return false;
  for (char ch : u.path)
    if ((unsigned char)ch <= 0x20 || ch == 0x7F) return false;
  out = u;
  return true;
}

// true for the hosts an http:// URL may name: 127.0.0.1 and localhost.
inline bool IsLoopbackHost(const std::string &host) { return host == "127.0.0.1" || host == "localhost"; }

}  // namespace platform
}  // namespace lhsync
