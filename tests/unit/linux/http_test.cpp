// HttpGet on Linux (libcurl opened at run time) against a server in the test.
#include <dlfcn.h>

#include <atomic>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "platform/http.h"
#include "platform/net.h"
#include "third_party/doctest/doctest.h"

using namespace lhsync;

namespace {

bool HaveCurl() {
  for (const char *n : {"libcurl.so.4", "libcurl-gnutls.so.4"}) {
    void *h = dlopen(n, RTLD_NOW | RTLD_LOCAL);
    if (h) {
      dlclose(h);
      return true;
    }
  }
  return false;
}

// One response per connection: status 200 and body.
struct Server {
  platform::TcpListener l;
  std::atomic<bool> stop{false};
  std::thread t;
  std::mutex mu;
  std::vector<std::string> requests;
  std::string body;

  explicit Server(std::string b) : body(std::move(b)) {
    REQUIRE(l.Listen(platform::kIpv4Loopback, 0));
    t = std::thread([this] {
      while (!stop) {
        platform::TcpStream s;
        if (!l.Accept(s, 0.05)) continue;
        std::string req;
        char buf[1024];
        while (req.find("\r\n\r\n") == std::string::npos) {
          int n = s.Read(buf, sizeof buf, 2.0);
          if (n <= 0) break;
          req.append(buf, (size_t)n);
        }
        {
          std::lock_guard<std::mutex> lock(mu);
          requests.push_back(req);
        }
        s.WriteAll("HTTP/1.1 200 OK\r\nContent-Length: " + std::to_string(body.size()) +
                       "\r\nConnection: close\r\n\r\n" + body,
                   5.0);
      }
    });
  }
  ~Server() {
    stop = true;
    t.join();
  }
  std::string Url(const char *path) const { return "http://127.0.0.1:" + std::to_string(l.port()) + path; }
};

}  // namespace

TEST_CASE("http: loopback GET") {
  if (!HaveCurl()) {
    MESSAGE("libcurl is absent; loopback GET skipped");
    return;
  }
  Server srv("{\"tag_name\":\"v2.1.0\"}");
  platform::HttpResponse r = platform::HttpGet(srv.Url("/repos/x/y/releases/latest"), "LHSync/2.0.0",
                                               "application/vnd.github+json", 5.0);
  CHECK(r.error == "");
  CHECK(r.status == 200);
  CHECK(r.body == "{\"tag_name\":\"v2.1.0\"}");
  std::lock_guard<std::mutex> lock(srv.mu);
  REQUIRE(srv.requests.size() == 1);
  const std::string &q = srv.requests[0];
  CHECK(q.rfind("GET /repos/x/y/releases/latest HTTP/1.1\r\n", 0) == 0);
  CHECK(q.find("User-Agent: LHSync/2.0.0\r\n") != std::string::npos);
  CHECK(q.find("Accept: application/vnd.github+json\r\n") != std::string::npos);
  CHECK(q.find("Cookie") == std::string::npos);
  CHECK(q.find("Authorization") == std::string::npos);
}

TEST_CASE("http: the body limit is 1 MiB") {
  if (!HaveCurl()) {
    MESSAGE("libcurl is absent; body limit skipped");
    return;
  }
  {
    Server srv(std::string(1 << 20, 'a'));
    platform::HttpResponse r = platform::HttpGet(srv.Url("/"), "LHSync/2.0.0", "", 10.0);
    CHECK(r.status == 200);
    CHECK(r.body.size() == (size_t)(1 << 20));
  }
  {
    Server srv(std::string((1 << 20) + 1, 'a'));
    platform::HttpResponse r = platform::HttpGet(srv.Url("/"), "LHSync/2.0.0", "", 10.0);
    CHECK(r.status == 0);
    CHECK(r.body.empty());
    CHECK(r.error == "body over 1 MiB");
  }
}

TEST_CASE("http: refused URLs") {
  platform::HttpResponse r = platform::HttpGet("http://192.168.0.1/x", "LHSync/2.0.0", "", 1.0);
  CHECK(r.status == 0);
  CHECK(r.error == "http only to 127.0.0.1");
  r = platform::HttpGet("ftp://127.0.0.1/x", "LHSync/2.0.0", "", 1.0);
  CHECK(r.error == "invalid url");
  r = platform::HttpGet("https://user@example.invalid/x", "LHSync/2.0.0", "", 1.0);
  CHECK(r.error == "invalid url");
}

TEST_CASE("http: a closed loopback port gives status 0 and an error") {
  if (!HaveCurl()) {
    MESSAGE("libcurl is absent: the error is the library's absence");
    platform::HttpResponse r = platform::HttpGet("http://127.0.0.1:9/", "LHSync/2.0.0", "", 1.0);
    CHECK(r.error == "libcurl not found");
    return;
  }
  platform::TcpListener l;
  REQUIRE(l.Listen(platform::kIpv4Loopback, 0));
  int port = l.port();
  l.Close();
  platform::HttpResponse r =
      platform::HttpGet("http://127.0.0.1:" + std::to_string(port) + "/", "LHSync/2.0.0", "", 2.0);
  CHECK(r.status == 0);
  CHECK(r.error.rfind("curl: ", 0) == 0);
}
