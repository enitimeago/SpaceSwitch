#include <filesystem>
#include <random>
#include <string>

#include "core/util/files.h"
#include "third_party/doctest/doctest.h"

using namespace lhsync;

namespace {

// A new empty folder under the system temp folder; removed by the destructor.
struct TempDir {
  std::filesystem::path path;
  TempDir() {
    std::random_device rd;
    path = std::filesystem::temp_directory_path() / ("lhsync-test-" + std::to_string(rd()) + std::to_string(rd()));
    std::filesystem::create_directories(path);
  }
  ~TempDir() {
    std::error_code ec;
    std::filesystem::remove_all(path, ec);
  }
  std::string File(const char *name) const { return (path / name).string(); }
};

}  // namespace

TEST_CASE("atomic write and read") {
  TempDir d;
  std::string f = d.File("settings.json");
  std::string out;
  CHECK(!ReadFile(f, out));
  CHECK(!FileExists(f));

  REQUIRE(WriteFileAtomic(f, "{\"a\":1}\n"));
  CHECK(ReadFile(f, out));
  CHECK(out == "{\"a\":1}\n");
  CHECK(!FileExists(f + ".tmp"));

  REQUIRE(WriteFileAtomic(f, std::string("bin\0ary\r\n", 9)));
  CHECK(ReadFile(f, out));
  CHECK(out == std::string("bin\0ary\r\n", 9));
  CHECK(!FileExists(f + ".tmp"));
}

TEST_CASE("atomic write into a missing folder fails and leaves nothing") {
  TempDir d;
  std::string f = d.File("missing/room.json");
  CHECK(!WriteFileAtomic(f, "x"));
  CHECK(!FileExists(f));
}

TEST_CASE("invalid-file rename") {
  TempDir d;
  std::string f = d.File("room.json");
  CHECK(InvalidPath(f) == f + ".invalid");
  CHECK(!RenameInvalid(f));

  REQUIRE(WriteFileAtomic(f, "{ broken"));
  CHECK(RenameInvalid(f));
  CHECK(!FileExists(f));
  std::string out;
  CHECK(ReadFile(f + ".invalid", out));
  CHECK(out == "{ broken");

  REQUIRE(WriteFileAtomic(f, "{ broken again"));
  CHECK(RenameInvalid(f));
  CHECK(ReadFile(f + ".invalid", out));
  CHECK(out == "{ broken again");

  REQUIRE(WriteFileAtomic(f, "{}"));
  CHECK(ReadFile(f, out));
  CHECK(out == "{}");
}
