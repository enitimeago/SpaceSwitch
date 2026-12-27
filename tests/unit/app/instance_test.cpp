// Single instance under a test name.
#include <atomic>

#include "platform/single_instance.h"
#include "tests/unit/app/test_util.h"

using namespace lhsync;

TEST_CASE("app instance name") {
#ifdef _WIN32
  CHECK(platform::AppInstanceName() == "LHSync-app");
#else
  CHECK(platform::AppInstanceName().rfind("lhsync-app-", 0) == 0);
#endif
}

TEST_CASE("a second start signals the first and does not hold the name") {
  std::string name = apptest::UniqueName("LHSync-test-app-");
  std::atomic<int> signals{0};
  platform::SingleInstance first;
  REQUIRE(first.Acquire(name, [&] { signals++; }));
  CHECK(first.held());

  platform::SingleInstance second;
  std::string error;
  CHECK_FALSE(second.Acquire(name, nullptr, &error));
  CHECK(error.empty());
  CHECK_FALSE(second.held());
  CHECK(apptest::WaitUntil([&] { return signals.load() == 1; }));

  platform::SingleInstance third;
  CHECK_FALSE(third.Acquire(name, nullptr));
  CHECK(apptest::WaitUntil([&] { return signals.load() == 2; }));

  first.Release();
  platform::SingleInstance fourth;
  CHECK(fourth.Acquire(name, nullptr));
}
