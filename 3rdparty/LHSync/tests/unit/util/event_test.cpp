#include <string>
#include <vector>

#include "core/util/event.h"
#include "third_party/doctest/doctest.h"

using namespace lhsync;

namespace {

struct Collect : EventSink {
  std::vector<std::string> lines;
  void OnEvent(const Event &e) override { lines.push_back(FormatEvent(e)); }
};

}  // namespace

TEST_CASE("event text") {
  Event e{12.5, "alignment.acquired", {FNum("yaw_deg", 1.23456, 2), FNum("t_m", -0.5, 3), FInt("stations", 2)}};
  CHECK(FormatEvent(e) == "alignment.acquired yaw_deg=1.23 t_m=-0.500 stations=2");

  Event bare{0, "tap.installed", {}};
  CHECK(FormatEvent(bare) == "tap.installed");

  Event q{0, "file.invalid", {FStr("path", "%LOCALAPPDATA%\\LHSync\\room.json"), FInt("line", 3), FBool("used", false)}};
  CHECK(FormatEvent(q) == "file.invalid path=%LOCALAPPDATA%\\LHSync\\room.json line=3 used=false");

  Event s{0, "headset.hello", {FStr("model", "Model A \"x\""), FStr("empty", ""), FStr("kv", "a=b")}};
  CHECK(FormatEvent(s) == "headset.hello model=\"Model A \\\"x\\\"\" empty=\"\" kv=\"a=b\"");
}

TEST_CASE("event sink") {
  Collect c;
  EventSink &sink = c;
  sink.OnEvent({1.0, "link.up", {FStr("addr", "192.168.0.10")}});
  REQUIRE(c.lines.size() == 1);
  CHECK(c.lines[0] == "link.up addr=192.168.0.10");
}
