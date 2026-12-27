// Version comparison and the update check against a local server.
#ifndef _WIN32
#include <dlfcn.h>
#endif

#include "app/update_check.h"
#include "platform/http.h"
#include "tests/unit/app/test_util.h"

using namespace lhsync;

TEST_CASE("versions compare as dotted numbers") {
  CHECK(CompareVersions("2.0.0", "2.0.1") < 0);
  CHECK(CompareVersions("2.0.1", "2.1.0") < 0);
  CHECK(CompareVersions("2.1.0", "10.0.0") < 0);
  CHECK(CompareVersions("2.0.0", "10.0.0") < 0);
  CHECK(CompareVersions("10.0.0", "2.1.0") > 0);
  CHECK(CompareVersions("2.0.0", "2.0.0") == 0);
  CHECK(CompareVersions("2.0", "2.0.0") == 0);
  CHECK(CompareVersions("v2.0.1", "2.0.0") > 0);
  CHECK(CompareVersions("V2.0.0", "v2.0.0") == 0);
  CHECK(CompareVersions("2.0.10", "2.0.9") > 0);
}

TEST_CASE("malformed tags") {
  for (const char *bad : {"", "v", "abc", "2..0", ".2.0", "2.0.", "2.0.0-beta", "2.0.0 ", "v-2.0", "2,0,0",
                          "latest", "1234567890.0"}) {
    bool ok = true;
    CompareVersions(bad, "2.0.0", &ok);
    CHECK_MESSAGE(!ok, bad);
  }
  std::vector<int> p;
  CHECK(ParseVersion("v2.10.3", p));
  CHECK(p == std::vector<int>{2, 10, 3});
}

TEST_CASE("URLs") {
  CHECK(ReleasesLatestApiUrl("https://api.github.com", "LHSync/LHSync") ==
        "https://api.github.com/repos/LHSync/LHSync/releases/latest");
  CHECK(ReleasesLatestApiUrl("http://127.0.0.1:8080/", "a/b") == "http://127.0.0.1:8080/repos/a/b/releases/latest");
  CHECK(ReleasePageUrl("LHSync/LHSync") == "https://github.com/LHSync/LHSync/releases/latest");
  // The build's repository (CMake option LHSYNC_REPOSITORY): <owner>/<name>.
  std::string repo = LHSYNC_REPOSITORY;
  size_t slash = repo.find('/');
  CHECK(slash != std::string::npos);
  CHECK(slash > 0);
  CHECK(slash + 1 < repo.size());
  CHECK(repo.find('/', slash + 1) == std::string::npos);
  platform::UrlParts u;
  REQUIRE(platform::ParseUrl("https://api.github.com/repos/x/y", u));
  CHECK(u.secure);
  CHECK(u.host == "api.github.com");
  CHECK(u.port == 443);
  CHECK(u.path == "/repos/x/y");
  REQUIRE(platform::ParseUrl("http://127.0.0.1:5000", u));
  CHECK(u.port == 5000);
  CHECK(u.path == "/");
  CHECK_FALSE(platform::ParseUrl("ftp://x/y", u));
  CHECK_FALSE(platform::ParseUrl("https://user@host/", u));
  CHECK_FALSE(platform::ParseUrl("https://host:99999/", u));
}

TEST_CASE("response bodies") {
  UpdateResult r = UpdateFromBody(200, R"({"tag_name":"v2.1.0","name":"LHSync 2.1.0"})", "2.0.0");
  CHECK(r.ok);
  CHECK(r.newer);
  CHECK(r.version == "2.1.0");
  r = UpdateFromBody(200, R"({"tag_name":"v2.0.0"})", "2.0.0");
  CHECK(r.ok);
  CHECK_FALSE(r.newer);
  r = UpdateFromBody(200, R"({"tag_name":"nightly"})", "2.0.0");
  CHECK_FALSE(r.ok);
  r = UpdateFromBody(200, "<html>", "2.0.0");
  CHECK_FALSE(r.ok);
  r = UpdateFromBody(404, R"({"message":"Not Found"})", "2.0.0");
  CHECK_FALSE(r.ok);
}

TEST_CASE("http to an address other than 127.0.0.1 is refused before any request") {
  platform::HttpResponse h = platform::HttpGet("http://192.168.0.1/x", "LHSync/2.0.0", "", 1.0);
  CHECK(h.status == 0);
#ifdef _WIN32
  CHECK(h.error == "http only to 127.0.0.1");
#endif
}

#ifdef _WIN32
TEST_CASE("update check against a local server") {
  apptest::HttpServer srv(200, R"({"tag_name":"v2.1.0","html_url":"https://github.com/LHSync/LHSync/releases/tag/v2.1.0"})");
  UpdateResult r = CheckForUpdate(srv.Base(), "LHSync/LHSync", "2.0.0");
  CHECK(r.ok);
  CHECK(r.newer);
  CHECK(r.version == "2.1.0");
  std::vector<std::string> reqs = srv.Requests();
  REQUIRE(reqs.size() == 1);
  CHECK(reqs[0].rfind("GET /repos/LHSync/LHSync/releases/latest HTTP/1.1\r\n", 0) == 0);
  CHECK(reqs[0].find("User-Agent: LHSync/2.0.0\r\n") != std::string::npos);
  CHECK(reqs[0].find("Cookie") == std::string::npos);
  CHECK(reqs[0].find("Authorization") == std::string::npos);
}

TEST_CASE("update check: a missing release") {
  apptest::HttpServer srv(404, R"({"message":"Not Found"})");
  UpdateResult r = CheckForUpdate(srv.Base(), "LHSync/LHSync", "2.0.0");
  CHECK_FALSE(r.ok);
  CHECK(r.error == "http status 404");
}
#else
TEST_CASE("update check on Linux against a local server, or the error of an absent libcurl") {
  void *curl = dlopen("libcurl.so.4", RTLD_NOW | RTLD_LOCAL);
  if (!curl) curl = dlopen("libcurl-gnutls.so.4", RTLD_NOW | RTLD_LOCAL);
  apptest::HttpServer srv(200, R"({"tag_name":"v2.1.0"})");
  UpdateResult r = CheckForUpdate(srv.Base(), "LHSync/LHSync", "2.0.0");
  if (!curl) {
    CHECK_FALSE(r.ok);
    CHECK(r.error == "libcurl not found");
    return;
  }
  dlclose(curl);
  CHECK(r.ok);
  CHECK(r.newer);
  CHECK(r.version == "2.1.0");
  std::vector<std::string> reqs = srv.Requests();
  REQUIRE(reqs.size() == 1);
  CHECK(reqs[0].rfind("GET /repos/LHSync/LHSync/releases/latest HTTP/1.1\r\n", 0) == 0);
  CHECK(reqs[0].find("User-Agent: LHSync/2.0.0\r\n") != std::string::npos);
}
#endif
