#include <string>

#include "core/util/strings.h"
#include "third_party/doctest/doctest.h"

using namespace lhsync;

TEST_CASE("Fmt") {
  CHECK(Fmt("%d %s %.2f", 3, "x", 0.125) == "3 x 0.12");
  CHECK(Fmt("%08x", 0xabcu) == "00000abc");
  std::string longer(3000, 'a');
  CHECK(Fmt("[%s]", longer.c_str()) == "[" + longer + "]");
  CHECK(Fmt("%s", "") == "");
}

TEST_CASE("string helpers") {
  CHECK(StartsWith("lhsync.dashboard", "lhsync."));
  CHECK(!StartsWith("lh", "lhsync"));
  CHECK(Trim("  a b \r\n") == "a b");
  CHECK(Trim(" \t ") == "");
  auto parts = Split("a,b,,c", ',');
  REQUIRE(parts.size() == 4);
  CHECK(parts[2] == "");
  CHECK(parts[3] == "c");
  CHECK(Split("", ',').size() == 1);
  CHECK(AlnumLower("Model-X 2 (Pro)") == "modelx2pro");
  CHECK(JoinPath("", "a.json") == "a.json");
  CHECK(JoinPath("dir", "a.json") == "dir/a.json");
  CHECK(JoinPath("dir/", "a.json") == "dir/a.json");
  CHECK(JoinPath("dir\\", "a.json") == "dir\\a.json");
}
