// HttpGet on Linux: libcurl, opened at run time (libcurl.so.4, else libcurl-gnutls.so.4).
#include <dlfcn.h>

#include <cstddef>
#include <mutex>

#include "platform/http.h"

namespace lhsync {
namespace platform {

namespace {

constexpr size_t kMaxBody = 1 << 20;
constexpr long kMaxRedirects = 5;

// curl/curl.h
constexpr int kCurlOk = 0;
constexpr long kGlobalDefault = 3;  // CURL_GLOBAL_SSL | CURL_GLOBAL_WIN32
constexpr int kOptWriteData = 10001;
constexpr int kOptUrl = 10002;
constexpr int kOptUserAgent = 10018;
constexpr int kOptHttpHeader = 10023;
constexpr int kOptWriteFunction = 20011;
constexpr int kOptFollowLocation = 52;
constexpr int kOptMaxRedirs = 68;
constexpr int kOptNoSignal = 99;
constexpr int kOptTimeoutMs = 155;
constexpr int kOptConnectTimeoutMs = 156;
constexpr int kOptNoProxy = 10177;
constexpr int kOptProtocols = 181;
constexpr int kOptRedirProtocols = 182;
constexpr long kProtoHttp = 1;
constexpr long kProtoHttps = 2;
constexpr int kInfoResponseCode = 0x200000 + 2;

struct Slist;
using WriteFn = size_t (*)(char *, size_t, size_t, void *);

struct Curl {
  void *lib = nullptr;
  int (*global_init)(long) = nullptr;
  void *(*easy_init)() = nullptr;
  int (*easy_setopt)(void *, int, ...) = nullptr;
  int (*easy_perform)(void *) = nullptr;
  int (*easy_getinfo)(void *, int, ...) = nullptr;
  void (*easy_cleanup)(void *) = nullptr;
  const char *(*easy_strerror)(int) = nullptr;
  Slist *(*slist_append)(Slist *, const char *) = nullptr;
  void (*slist_free_all)(Slist *) = nullptr;
  bool ok = false;
};

template <class T>
bool Sym(void *lib, const char *name, T &out) {
  out = reinterpret_cast<T>(dlsym(lib, name));
  return out != nullptr;
}

const Curl &LoadCurl() {
  static Curl c;
  static std::once_flag once;
  std::call_once(once, [] {
    for (const char *name : {"libcurl.so.4", "libcurl-gnutls.so.4"}) {
      c.lib = dlopen(name, RTLD_NOW | RTLD_LOCAL);
      if (c.lib) break;
    }
    if (!c.lib) return;
    c.ok = Sym(c.lib, "curl_global_init", c.global_init) && Sym(c.lib, "curl_easy_init", c.easy_init) &&
           Sym(c.lib, "curl_easy_setopt", c.easy_setopt) && Sym(c.lib, "curl_easy_perform", c.easy_perform) &&
           Sym(c.lib, "curl_easy_getinfo", c.easy_getinfo) && Sym(c.lib, "curl_easy_cleanup", c.easy_cleanup) &&
           Sym(c.lib, "curl_easy_strerror", c.easy_strerror) && Sym(c.lib, "curl_slist_append", c.slist_append) &&
           Sym(c.lib, "curl_slist_free_all", c.slist_free_all);
    if (c.ok) c.ok = c.global_init(kGlobalDefault) == kCurlOk;
  });
  return c;
}

struct Sink {
  std::string body;
  bool over = false;
};

size_t Write(char *data, size_t size, size_t n, void *user) {
  Sink *s = static_cast<Sink *>(user);
  size_t bytes = size * n;
  if (s->body.size() + bytes > kMaxBody) {
    s->over = true;
    return 0;  // libcurl ends the transfer with CURLE_WRITE_ERROR
  }
  s->body.append(data, bytes);
  return bytes;
}

}  // namespace

HttpResponse HttpGet(const std::string &url, const std::string &user_agent, const std::string &accept,
                     double timeout_s) {
  HttpResponse r;
  UrlParts u;
  if (!ParseUrl(url, u)) {
    r.error = "invalid url";
    return r;
  }
  if (!u.secure && !IsLoopbackHost(u.host)) {
    r.error = "http only to 127.0.0.1";
    return r;
  }
  const Curl &c = LoadCurl();
  if (!c.ok) {
    r.error = "libcurl not found";
    return r;
  }
  void *h = c.easy_init();
  if (!h) {
    r.error = "curl_easy_init failed";
    return r;
  }
  long ms = (long)(timeout_s * 1000.0);
  if (ms <= 0) ms = 1;
  Sink sink;
  Slist *headers = nullptr;
  if (!accept.empty()) headers = c.slist_append(nullptr, ("Accept: " + accept).c_str());
  c.easy_setopt(h, kOptUrl, url.c_str());
  c.easy_setopt(h, kOptUserAgent, user_agent.c_str());
  if (headers) c.easy_setopt(h, kOptHttpHeader, headers);
  c.easy_setopt(h, kOptWriteFunction, (WriteFn)&Write);
  c.easy_setopt(h, kOptWriteData, (void *)&sink);
  c.easy_setopt(h, kOptNoSignal, 1L);
  c.easy_setopt(h, kOptTimeoutMs, ms);
  c.easy_setopt(h, kOptConnectTimeoutMs, ms);
  c.easy_setopt(h, kOptProtocols, u.secure ? kProtoHttps : kProtoHttp);
  // Redirects: https targets only, at most kMaxRedirects.
  c.easy_setopt(h, kOptFollowLocation, 1L);
  c.easy_setopt(h, kOptMaxRedirs, kMaxRedirects);
  c.easy_setopt(h, kOptRedirProtocols, kProtoHttps);
  // Loopback requests go direct; others use the proxy of the environment.
  if (!u.secure) c.easy_setopt(h, kOptNoProxy, "*");
  int rc = c.easy_perform(h);
  long status = 0;
  if (rc == kCurlOk) c.easy_getinfo(h, kInfoResponseCode, &status);
  if (sink.over) {
    r.error = "body over 1 MiB";
  } else if (rc != kCurlOk) {
    const char *e = c.easy_strerror(rc);
    r.error = std::string("curl: ") + (e ? e : "error") + " (" + std::to_string(rc) + ")";
  } else {
    r.status = (int)status;
    r.body = std::move(sink.body);
  }
  c.easy_cleanup(h);
  if (headers) c.slist_free_all(headers);
  return r;
}

}  // namespace platform
}  // namespace lhsync
