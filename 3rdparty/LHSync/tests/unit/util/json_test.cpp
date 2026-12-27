#include <cmath>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <string>

#include "core/util/json.h"
#include "third_party/doctest/doctest.h"

using namespace lhsync;

TEST_CASE("reader: valid documents") {
  JVal v;
  REQUIRE(JParse(" {\"a\": 1.5, \"b\": [1, -2e3, 0.08], \"c\": \"x\\ny\\u00e9\", \"d\": true, \"e\": false, \"f\": null,"
                 " \"g\": {}, \"h\": []}\n",
                 v));
  CHECK(v.t == JVal::Obj);
  CHECK(v.get("a")->num() == 1.5);
  auto b = v.get("b")->nums();
  REQUIRE(b.size() == 3);
  CHECK(b[1] == -2000);
  CHECK(b[2] == 0.08);
  CHECK(v.get("c")->s == "x\ny\xC3\xA9");
  CHECK(v.get("d")->b == true);
  CHECK(v.get("e")->t == JVal::Bool);
  CHECK(v.get("e")->b == false);
  CHECK(v.get("f")->t == JVal::Null);
  CHECK(v.get("g")->t == JVal::Obj);
  CHECK(v.get("h")->t == JVal::Arr);
  CHECK(v.get("missing") == nullptr);
  CHECK(v.get("c")->num(7) == 7);
}

TEST_CASE("reader: numbers go through strtod") {
  const char *texts[] = {"0.08", "-0", "1e-300", "123456789.123456789", "+12.5E+2", ".5", "1e400", "1.2.3"};
  for (const char *t : texts) {
    JVal v;
    REQUIRE(JParse(t, v));
    double want = strtod(t, nullptr);
    CHECK(std::memcmp(&v.n, &want, sizeof want) == 0);
  }
}

TEST_CASE("reader: malformed input") {
  const char *bad[] = {"", "{", "[1, 2", "{\"a\" 1}", "{\"a\": 1,}", "[1,]", "tru", "\"abc", "{a: 1}", "1 2",
                       "[1] x", "\"\\u12\"", "{\"a\": }", "nul"};
  for (const char *t : bad) {
    JVal v;
    CHECK_MESSAGE(!JParse(t, v), t);
  }
  std::string deep(70, '[');
  deep += std::string(70, ']');
  JVal v;
  CHECK(!JParse(deep, v));
  std::string ok(60, '[');
  ok += std::string(60, ']');
  JVal w;
  CHECK(JParse(ok, w));
}

TEST_CASE("reader: error line") {
  JVal v;
  int line = 0;
  CHECK(!JParse("{\n  \"a\": 1,\n  \"b\" 2\n}\n", v, &line));
  CHECK(line == 3);
}

TEST_CASE("writer: doubles round trip with the shortest text") {
  const double values[] = {0.08, 1.0 / 15, 1e-300, 123456789.123456789, 0.0, -0.0, 1.0, -2.5, 1e21,
                           5e-324, std::numeric_limits<double>::max(), 0.1 + 0.2, 3.141592653589793};
  for (double d : values) {
    std::string s = JNumber(d);
    JVal v;
    REQUIRE(JParse(s, v));
    CHECK(std::memcmp(&v.n, &d, sizeof d) == 0);
  }
  CHECK(JNumber(0.08) == "0.08");
  CHECK(JNumber(1e-300) == "1e-300");
  CHECK(JNumber(1.0) == "1");
  CHECK(JNumber(123456789.123456789) == "123456789.12345679");
  CHECK(JNumber(1.0 / 15) == "0.06666666666666667");
  CHECK(JNumber(std::numeric_limits<double>::infinity()) == "null");
  CHECK(JNumber(std::nan("")) == "null");
}

TEST_CASE("writer: structure and escaping") {
  JsonWriter w;
  w.BeginObject()
      .Key("s").Str("a\"b\\c\n\x01")
      .Key("i").Int(-42)
      .Key("b").Bool(true)
      .Key("n").Null()
      .Key("a").BeginArray().Num(0.5).Num(2).EndArray()
      .Key("o").BeginObject().EndObject()
      .EndObject();
  CHECK(w.str() == "{\"s\":\"a\\\"b\\\\c\\n\\u0001\",\"i\":-42,\"b\":true,\"n\":null,\"a\":[0.5,2],\"o\":{}}");

  JVal v;
  REQUIRE(JParse(w.str(), v));
  CHECK(v.get("s")->s == "a\"b\\c\n\x01");
  CHECK(v.get("i")->num() == -42);
}

TEST_CASE("writer: indented output reads back") {
  JVal v;
  REQUIRE(JParse("{\"version\":1,\"hosts\":[],\"list\":[1,2,{\"k\":\"v\"}],\"x\":0.08}", v));
  std::string text = JWrite(v, 2);
  CHECK(text == "{\n  \"version\": 1,\n  \"hosts\": [],\n  \"list\": [\n    1,\n    2,\n    {\n      \"k\": \"v\"\n    }\n"
                "  ],\n  \"x\": 0.08\n}");
  JVal back;
  REQUIRE(JParse(text, back));
  CHECK(JWrite(back) == JWrite(v));
}
