#include "hosts/monado/runtime_manifest.h"

#include <sys/stat.h>
#include <unistd.h>

#include <map>
#include <set>
#include <string>

#include "core/util/files.h"
#include "tests/unit/monado/test_files.h"
#include "third_party/doctest/doctest.h"

using namespace lhsync;
using namespace lhsync::monado;
using namespace lhsync::monado_test;

namespace {

EnvFn Env(std::map<std::string, std::string> vars) {
  return [vars](const char *n) -> const char * {
    auto it = vars.find(n);
    return it == vars.end() ? nullptr : it->second.c_str();
  };
}

std::string Text(const std::string &fixture) {
  std::string t;
  REQUIRE(ReadFile(Fixture(fixture), t));
  return t;
}

}  // namespace

TEST_CASE("manifest: lookup order") {
  auto all = RuntimeManifestCandidates(Env({{"XR_RUNTIME_JSON", "/opt/rt/manifest.json"},
                                            {"XDG_CONFIG_HOME", "/cfg"},
                                            {"XDG_CONFIG_DIRS", "/a:/b"},
                                            {"HOME", "/var/empty"}}));
  // As the app (PcInstallOptionsFromEnv) and the OpenXR loader look.
  CHECK(all == std::vector<std::string>{"/opt/rt/manifest.json", "/cfg/openxr/1/active_runtime.json",
                                        "/a/openxr/1/active_runtime.json", "/b/openxr/1/active_runtime.json",
                                        "/etc/openxr/1/active_runtime.json"});

  auto home = RuntimeManifestCandidates(Env({{"XR_RUNTIME_JSON", ""}, {"HOME", "/var/empty"}}));
  REQUIRE(home.size() == 3);
  CHECK(home[0] == "/var/empty/.config/openxr/1/active_runtime.json");

  auto none = RuntimeManifestCandidates(Env({}));
  CHECK(none == std::vector<std::string>{"/etc/xdg/openxr/1/active_runtime.json", "/etc/openxr/1/active_runtime.json"});
}

TEST_CASE("manifest: the first readable candidate") {
  EnvFn env = Env({{"XR_RUNTIME_JSON", "/a.json"}, {"XDG_CONFIG_HOME", "/cfg"}});
  std::set<std::string> present = {"/cfg/openxr/1/active_runtime.json", "/etc/xdg/openxr/1/active_runtime.json"};
  auto readable = [&](const std::string &p) { return present.count(p) > 0; };
  CHECK(FindRuntimeManifest(env, readable) == "/cfg/openxr/1/active_runtime.json");
  present.insert("/a.json");
  CHECK(FindRuntimeManifest(env, readable) == "/a.json");
  present.clear();
  CHECK(FindRuntimeManifest(env, readable).empty());
}

TEST_CASE("manifest: fixture files in a temporary config folder") {
  TempDir dir;
  REQUIRE(!dir.path().empty());
  std::string cfg = dir.path() + "/cfg";
  REQUIRE(mkdir(cfg.c_str(), 0700) == 0);
  REQUIRE(mkdir((cfg + "/openxr").c_str(), 0700) == 0);
  REQUIRE(mkdir((cfg + "/openxr/1").c_str(), 0700) == 0);
  std::string active = cfg + "/openxr/1/active_runtime.json";
  REQUIRE(WriteFileAtomic(active, Text("manifest_absolute.json")));
  EnvFn env = Env({{"XDG_CONFIG_HOME", cfg}});
  auto readable = [](const std::string &p) { return access(p.c_str(), R_OK) == 0; };
  std::string found = FindRuntimeManifest(env, readable);
  CHECK(found == active);
  std::string text;
  REQUIRE(ReadFile(found, text));
  CHECK(LibMonadoPath(found, text) == "/usr/lib/wivrn/libmonado.so");
  CHECK(RuntimeName(text) == "WiVRn");
}

TEST_CASE("manifest: a relative MND_libmonado_path is taken against the manifest's real folder") {
  TempDir dir;
  REQUIRE(!dir.path().empty());
  // <tmp>/usr/share/openxr/1/openxr_monado.json, <tmp>/usr/lib/libmonado.so, link <tmp>/cfg/active_runtime.json.
  std::string root = dir.path();
  for (const char *d : {"/usr", "/usr/share", "/usr/share/openxr", "/usr/share/openxr/1", "/usr/lib", "/cfg"})
    REQUIRE(mkdir((root + d).c_str(), 0700) == 0);
  std::string real = root + "/usr/share/openxr/1/openxr_monado.json";
  REQUIRE(WriteFileAtomic(real, Text("manifest_relative.json")));
  REQUIRE(WriteFileAtomic(root + "/usr/lib/libmonado.so", "x"));
  std::string link = root + "/cfg/active_runtime.json";
  REQUIRE(symlink(real.c_str(), link.c_str()) == 0);
  std::string text = Text("manifest_relative.json");

  char buf[4096];
  REQUIRE(realpath((root + "/usr/lib/libmonado.so").c_str(), buf));
  std::string want = buf;
  CHECK(LibMonadoPath(link, text) == want);
  CHECK(LibMonadoPath(real, text) == want);

  // A relative path that does not exist stays joined to the real folder.
  std::string missing = "{\"runtime\": {\"MND_libmonado_path\": \"lib/none.so\"}}";
  REQUIRE(realpath((root + "/usr/share/openxr/1").c_str(), buf));
  CHECK(LibMonadoPath(link, missing) == std::string(buf) + "/lib/none.so");
}

TEST_CASE("manifest: no MND_libmonado_path, not JSON") {
  CHECK(LibMonadoPath("/etc/xdg/openxr/1/active_runtime.json", Text("manifest_no_libmonado.json")).empty());
  CHECK(LibMonadoPath("/etc/xdg/openxr/1/active_runtime.json", "{").empty());
  CHECK(RuntimeName(Text("manifest_no_libmonado.json")).empty());
}

TEST_CASE("manifest: streamer id") {
  CHECK(StreamerId({"Monado(XRT) by Collabora et al", "/usr/share/openxr/1/openxr_wivrn.json"}) == "wivrn");
  CHECK(StreamerId({"WiVRn"}) == "wivrn");
  CHECK(StreamerId({"Monado(XRT) by Collabora et al", "/usr/lib/libmonado.so"}) == "monado");
  CHECK(StreamerId({}) == "monado");
}
