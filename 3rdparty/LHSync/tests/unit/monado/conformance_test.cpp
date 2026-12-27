// The host conformance checks against MonadoHost on a fake runtime and against FakeHost.
#include <string>

#include "hosts/monado/monado_host.h"
#include "tests/unit/monado/conformance.h"
#include "tests/unit/monado/fakes.h"
#include "tests/unit/monado/test_files.h"
#include "third_party/doctest/doctest.h"
#include "tools/fake_host/fake_host.h"

using namespace lhsync;
using namespace lhsync::monado_test;

TEST_CASE("conformance: MonadoHost on a fake runtime") {
  auto rt = StandardRuntime();
  monado::MonadoHostOptions o = FakeOptions(rt, nullptr, true);
  o.lighthousedb_path = Fixture("lighthousedb_tie.json");
  monado::MonadoHost h(o);
  h.Hmd();  // starts the runtime thread
  conformance::Hooks hooks;
  hooks.runtime_unchanged = [rt] {
    std::lock_guard<std::mutex> g(rt->m);
    return rt->sets.empty();
  };
  conformance::CheckHostConformance(h, hooks);
  h.Close();
}

TEST_CASE("conformance: MonadoHost without a runtime answers at once") {
  monado::MonadoHostOptions o;
  o.open_on_first_call = true;
  monado::MonadoHost h(o);
  CHECK(conformance::Quick([&] { h.Hmd(); }));
  CHECK(!h.Hmd().present);
  CHECK(h.Devices().empty());
  StationSnapshot s;
  CHECK(!h.Stations(s));
  CHECK(h.Warnings().empty());
  CHECK(h.Stats().section == "origin");
  h.Stop();
  h.Close();
}

TEST_CASE("conformance: FakeHost") {
  fake_host::Script script;
  std::string err;
  REQUIRE(fake_host::ParseScript(
      R"({"name": "fake", "title": "Fake",
          "hmd": {"present": true, "model": "Streamed HMD", "serial": "HMD-0001", "streamer": "fake"},
          "devices": [{"id": 3, "serial": "LHR-00000001", "pose": {"path": "still", "p": [0, 1, 0], "rate_hz": 50}}],
          "stations": [{"t": 0, "stations": [{"serial": "LHB-00000001", "p": [1, 2, 0], "q": [1, 0, 0, 0],
                                              "channel": 1, "generation": 2}]}],
          "head": {"path": "still", "p": [0, 1.6, 0], "q": [1, 0, 0, 0], "rate_hz": 90},
          "stats": {"section": "tap", "flags": {"installed": true}, "numbers": {"calls": 0}}})",
      &script, &err));
  fake_host::FakeHost h(script);
  conformance::Hooks hooks;
  hooks.runtime_unchanged = [&h] { return h.first_active_apply() < 0; };
  conformance::CheckHostConformance(h, hooks);
}
