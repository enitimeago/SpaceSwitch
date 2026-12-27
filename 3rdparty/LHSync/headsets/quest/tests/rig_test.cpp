// Rig parser of this headset module: its payload fixture.
#include <string>

#include "tests/unit/core_rig/rig_checks.h"

using namespace lhsync;
using namespace lhsync::rig_checks;

TEST_CASE("quest payload") {
  CameraRig rig;
  RigTraits traits;
  std::string err, id;
  REQUIRE_MESSAGE(ParseRig(Fixture("quest"), rig, traits, &err, &id), err);
  CHECK(id == "quest");
  CHECK(rig.Count() == 2);
  CHECK(rig.cams[0].valid);
  CHECK(rig.cams[1].valid);
  CHECK(!rig.cams[4].valid);  // rolling shutter
  CHECK(rig.cams[0].lens.model == LensModel::Fisheye62);
  CHECK(rig.cams[0].lens.fx == 272.5);
  CHECK(rig.cams[0].lens.fy == 272.5);
  CHECK(Same(rig.cams[0].ir_scale, 1 / 1.00434));
  CHECK(rig.cams[0].t.x == -0.045);
  CHECK(rig.codename == "seacliff");
  CHECK(!traits.exact_time);
  CHECK(!traits.dim_dots);
  REQUIRE(traits.grid_periods_s.size() == 2);
  CHECK(Same(traits.grid_periods_s[0], 3 / 37.5));
  CHECK(Same(traits.grid_periods_s[1], 3 / 45.0));
  CHECK(rig.Unused().empty());
  CheckLhsyncRoundTrip(rig, traits);
}

TEST_CASE("quest payload: no ray from a rolling-shutter camera") {
  CameraRig rig;
  RigTraits traits;
  REQUIRE(ParseRig(Fixture("quest"), rig, traits, nullptr));
  V3 o, d;
  CHECK(!rig.Ray(4, 100, 100, o, d));
}
