// Every line lhsyncd sends (headsets/common/link_lines.c). Serials and models are made up.
#include <cstring>
#include <string>

#include "headsets/common/link_lines.h"
#include "third_party/doctest/doctest.h"

namespace {

ll_identity Identity(const char *codename) {
  ll_identity id{};
  id.serial = "LHB-00000001";
  id.model = "Test_Headset";
  id.fw = "12345678901234567";
  id.module = "v2.0.0";
  id.part = "2.0.0";
  id.codename = codename;
  return id;
}

}  // namespace

TEST_CASE("link lines: discovery") {
  ll_identity id = Identity("seacliff");
  char b[256];
  int n = ll_discovery_reply(b, sizeof b, &id, 47280, 0, "192.168.0.20,192.168.0.21");
  CHECK(std::string(b) == "QLHS 1 LHB-00000001 47280 Test_Headset idle part=2.0.0 peers=192.168.0.20,192.168.0.21");
  CHECK(n == (int)std::string(b).size());
  ll_discovery_reply(b, sizeof b, &id, 47280, 1, "-");
  CHECK(std::string(b) == "QLHS 1 LHB-00000001 47280 Test_Headset capturing part=2.0.0 peers=-");
  ll_discovery_reply(b, sizeof b, &id, 47280, 1, "");
  CHECK(std::string(b) == "QLHS 1 LHB-00000001 47280 Test_Headset capturing part=2.0.0 peers=-");
  CHECK(ll_discovery_reply(b, 20, &id, 47280, 1, "-") == -1);
  CHECK(ll_is_discovery_query("QLHS?", 5));
  CHECK(ll_is_discovery_query("QLHS? extra", 11));
  CHECK_FALSE(ll_is_discovery_query("QLHS", 4));
  CHECK_FALSE(ll_is_discovery_query("QLHX?", 5));
}

TEST_CASE("link lines: hello") {
  char b[512];
  ll_identity id = Identity("seacliff");
  int n = ll_hello(b, sizeof b, &id, -1, nullptr);
  CHECK(std::string(b) ==
        "H QuestLHSync 1 serial=LHB-00000001 model=Test_Headset fw=12345678901234567 module=v2.0.0 part=2.0.0 "
        "codename=seacliff\n");
  CHECK(n == (int)std::string(b).size());
  id = Identity("");
  id.fw = "";
  ll_hello(b, sizeof b, &id, -1, nullptr);
  CHECK(std::string(b) == "H QuestLHSync 1 serial=LHB-00000001 model=Test_Headset fw= module=v2.0.0 part=2.0.0\n");
  id = Identity(nullptr);
  ll_hello(b, sizeof b, &id, -1, nullptr);
  CHECK(std::string(b) ==
        "H QuestLHSync 1 serial=LHB-00000001 model=Test_Headset fw=12345678901234567 module=v2.0.0 part=2.0.0\n");
  CHECK(ll_hello(b, 40, &id, -1, nullptr) == -1);
}

TEST_CASE("link lines: a part that updates itself") {
  char b[512];
  ll_identity id = Identity("");
  id.update = 1;
  ll_hello(b, sizeof b, &id, -1, nullptr);
  CHECK(std::string(b) ==
        "H QuestLHSync 1 serial=LHB-00000001 model=Test_Headset fw=12345678901234567 module=v2.0.0 part=2.0.0 "
        "update=1\n");
  CHECK(ll_hello(b, 105, &id, -1, nullptr) == -1);  // the hello without update=1 fits
  CHECK(ll_is_update_request("R update"));
  CHECK(ll_is_update_request("R update\r"));
  for (const char *other : {"R updates", "R", "R  update", "P 1 2", ""}) CHECK_FALSE(ll_is_update_request(other));
}

TEST_CASE("link lines: values with spaces") {
  char s[] = "Steam Frame\tX";
  ll_underscores(s);
  CHECK(std::string(s) == "Steam_Frame_X");
}

TEST_CASE("link lines: calibration header") {
  char b[128];
  CHECK(ll_calibration(b, sizeof b, 123456, "online/calib-1.json") == 29);
  CHECK(std::string(b) == "C 123456 online/calib-1.json\n");
}

TEST_CASE("link lines: messages and self-check results") {
  char b[256];
  ll_message(b, sizeof b, 'E', "no camera calibration in /persist/calibration");
  CHECK(std::string(b) == "E no camera calibration in /persist/calibration\n");
  ll_message(b, sizeof b, 'E', "socket_missing /run/user/1000/lhsync/xrfds.sock is absent");
  CHECK(std::string(b) == "E socket_missing /run/user/1000/lhsync/xrfds.sock is absent\n");
  ll_message(b, sizeof b, 'I', "frame driver registered again");
  CHECK(std::string(b) == "I frame driver registered again\n");
  ll_message(b, sizeof b, 'W', "lhsight exited (status 512), restarting in 2 s");
  CHECK(std::string(b) == "W lhsight exited (status 512), restarting in 2 s\n");
}

TEST_CASE("link lines: stray reader output") {
  char b[300];
  const char *text = "Error: unable to attach";
  int n = ll_stray(b, sizeof b, "frida", text, 23);
  CHECK(std::string(b) == "E frida: Error: unable to attach\n");
  CHECK(n == 33);
  std::string longer(400, 'x');
  n = ll_stray(b, sizeof b, "lhsight", longer.c_str(), longer.size());
  CHECK(n == (int)(std::string("E lhsight: ").size() + 250 + 1));
}

TEST_CASE("link lines: reader records") {
  CHECK(ll_is_record("F 2 1 2 3 -1\n", 13));
  CHECK(ll_is_record("T 1 scans 0\n", 12));
  CHECK(ll_is_record("I x\n", 4));
  CHECK(ll_is_record("W x\n", 4));
  CHECK(ll_is_record("E x\n", 4));
  CHECK_FALSE(ll_is_record("Q 1 2 3\n", 8));
  CHECK_FALSE(ll_is_record("Fx\n", 3));
  CHECK_FALSE(ll_is_record("F", 1));
}

TEST_CASE("link lines: the reader's cameras read") {
  char u[8];
  REQUIRE(ll_parse_use("U 0,2\n", 6, u, sizeof u));
  CHECK(std::string(u) == "0,2");
  REQUIRE(ll_parse_use("U 3", 3, u, sizeof u));
  CHECK(std::string(u) == "3");
  REQUIRE(ll_parse_use("U 0,1,2\n", 8, u, sizeof u));
  CHECK(std::string(u) == "0,1,2");
  REQUIRE(ll_parse_use("U 0,1,2,3\n", 10, u, sizeof u));  // 7 bytes and the terminator fill u
  CHECK(std::string(u) == "0,1,2,3");
  CHECK_FALSE(ll_parse_use("U 0,1,2,3,4\n", 12, u, sizeof u));
  for (const char *bad : {"U \n", "U ,2\n", "U 2,\n", "U 0,,2\n", "U 0 2\n", "U a\n", "F 0,2\n", "U0,2\n", "U"})
    CHECK_FALSE(ll_parse_use(bad, std::strlen(bad), u, sizeof u));
  CHECK_FALSE(ll_is_record("U 0,2\n", 6));
}

TEST_CASE("link lines: clock round trip") {
  unsigned seq = 0;
  long long pc = 0;
  REQUIRE(ll_parse_ping("P 17 8305891761000000", &seq, &pc));
  CHECK(seq == 17);
  CHECK(pc == 8305891761000000ll);
  CHECK_FALSE(ll_parse_ping("Q 17 1", &seq, &pc));
  CHECK_FALSE(ll_parse_ping("P x", &seq, &pc));
  char b[96];
  int n = ll_pong(b, sizeof b, 17, 8305891761000000ll, 63941664912000000ll);
  CHECK(std::string(b) == "Q 17 8305891761000000 63941664912000000\n");
  CHECK(n == 40);
}
