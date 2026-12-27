#include "core/util/device_id.h"
#include "third_party/doctest/doctest.h"

using namespace lhsync;

// Expected device ids of made-up serials.
TEST_CASE("device id") {
  CHECK(DeviceId("LHB-00000001") == "94b7ef57");
  CHECK(DeviceId("LHR-00000001") == "726102c7");
  CHECK(DeviceId("LHR-00000002") == "7361045a");
  CHECK(DeviceId("SERIAL-0001") == "0898ff0f");
  CHECK(DeviceId("A") == "c40bf6cc");
  CHECK(DeviceId("unknown") == "");
  CHECK(DeviceId("") == "");
}
