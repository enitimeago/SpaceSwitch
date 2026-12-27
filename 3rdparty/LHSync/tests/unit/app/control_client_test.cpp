// Control client against an endpoint server under a test name.
#include "app/control_client.h"
#include "tests/unit/app/test_util.h"

using namespace lhsync;
using apptest::TestServer;
using apptest::WaitUntil;

namespace {

const char *kHello =
    R"({"type":"hello","protocol":1,"version":"2.0.0","pid":1234,"host":"steamvr","os":"windows","data_dir":"X:\\LHSync"})";
const char *kStatus = R"({"type":"status","t":12.5,"state":"aligned","alignment":{"has":true,"median_deg":0.4},)"
                      R"("settings":{"check_updates":false}})";
const char *kEvent = R"({"type":"event","t":13,"code":"alignment.acquired","text":"alignment.acquired yaw_deg=3.1"})";

ControlClient::Options Opts(const std::string &name) {
  ControlClient::Options o;
  o.endpoint = name;
  o.retry_s = 0.2;
  return o;
}

// Polls the client into the model until cond holds.
bool PollUntil(ControlClient &c, pages::PageModel &m, const std::function<bool()> &cond, double timeout_s = 10) {
  return WaitUntil(
      [&] {
        c.Poll(m);
        return cond();
      },
      timeout_s);
}

}  // namespace

TEST_CASE("control client defaults") {
  ControlClient::Options o;
  CHECK(o.retry_s == 1.0);
  CHECK(o.silence_s == 3.0);
  CHECK(o.max_line_bytes == (size_t)1 << 20);
}

TEST_CASE("hello, status and event reach the model") {
  std::string name = apptest::UniqueName("lhsync-test-cc-");
  TestServer srv;
  srv.greeting = {kHello, kStatus, kEvent};
  REQUIRE(srv.Start(name));
  ControlClient c(Opts(name));
  c.Start();
  pages::PageModel m;
  REQUIRE(PollUntil(c, m, [&] { return m.status.received && !m.events.empty(); }));
  CHECK(m.host == "steamvr");
  CHECK(m.service_version == "2.0.0");
  CHECK(m.data_dir == "X:\\LHSync");
  CHECK(m.status.state == "aligned");
  CHECK(m.events.back().code == "alignment.acquired");
  CHECK_FALSE(m.not_responding);
  CHECK(c.connected());
}

TEST_CASE("commands carry rising ids; a failed reply becomes an event") {
  std::string name = apptest::UniqueName("lhsync-test-cc-");
  TestServer srv;
  srv.greeting = {kHello, kStatus};
  srv.on_line = [&](platform::EndpointServer::ClientId id, const std::string &line) {
    if (line.find("\"cmd\":\"reset_room\"") != std::string::npos)
      srv.server.Send(id, R"({"type":"reply","id":2,"ok":false,"error":"no room"})");
    else
      srv.server.Send(id, R"({"type":"reply","id":1,"ok":true,"error":""})");
  };
  REQUIRE(srv.Start(name));
  ControlClient c(Opts(name));
  c.Start();
  pages::PageModel m;
  REQUIRE(PollUntil(c, m, [&] { return m.status.received; }));
  pages::Command realign;
  realign.kind = pages::Command::Realign;
  pages::Command reset;
  reset.kind = pages::Command::ResetRoom;
  pages::Command open;
  open.kind = pages::Command::OpenLog;
  CHECK(c.Send(realign) == 1);
  CHECK(c.Send(reset) == 2);
  CHECK(c.Send(open) == 0);
  REQUIRE(PollUntil(c, m, [&] { return !m.events.empty(); }));
  std::vector<std::string> lines = srv.Lines();
  REQUIRE(lines.size() == 2);
  CHECK(lines[0] == R"({"type":"command","id":1,"cmd":"realign"})");
  CHECK(lines[1] == R"({"type":"command","id":2,"cmd":"reset_room"})");
  REQUIRE(m.events.size() == 1);
  CHECK(m.events.back().code == "command.failed");
  CHECK(m.events.back().text == "command.failed cmd=reset_room error=no room");
  CHECK(m.events.back().t == 12.5);
}

TEST_CASE("lines over the limit and lines that are no JSON object are dropped and counted") {
  std::string name = apptest::UniqueName("lhsync-test-cc-");
  TestServer srv;
  std::string big = R"({"type":"event","t":1,"code":"big","text":")" + std::string(300, 'a') + "\"}";
  srv.greeting = {kHello, big, "not json", "[1,2]", kEvent};
  REQUIRE(srv.Start(name));
  ControlClient::Options o = Opts(name);
  o.max_line_bytes = 200;
  ControlClient c(o);
  c.Start();
  pages::PageModel m;
  REQUIRE(PollUntil(c, m, [&] { return !m.events.empty(); }));
  ControlClient::Stats s = c.stats();
  CHECK(s.dropped_long == 1);
  CHECK(s.dropped_invalid == 2);
  CHECK(s.disconnects == 0);
  REQUIRE(m.events.size() == 1);
  CHECK(m.events.back().code == "alignment.acquired");
}

TEST_CASE("a line over 1 MiB is dropped") {
  std::string name = apptest::UniqueName("lhsync-test-cc-");
  TestServer srv;
  std::string huge = R"({"type":"event","t":1,"code":"huge","text":")" + std::string((1 << 20) + 1000, 'a') + "\"}";
  srv.greeting = {kHello, huge, kEvent};
  REQUIRE(srv.Start(name));
  ControlClient c(Opts(name));
  c.Start();
  REQUIRE(WaitUntil([&] { return srv.Connects() >= 1; }));
  // A later connection, after a disconnect at the long line, gets no long line.
  {
    std::lock_guard<std::mutex> lock(srv.mu);
    srv.greeting = {kHello, kEvent};
  }
  pages::PageModel m;
  REQUIRE(PollUntil(c, m, [&] { return !m.events.empty(); }));
  for (auto &e : m.events) CHECK(e.code != "huge");
  CHECK(m.events.back().code == "alignment.acquired");
  ControlClient::Stats s = c.stats();
  CHECK(s.dropped_long + s.disconnects >= 1);
}

TEST_CASE("reconnect after the server restarts") {
  std::string name = apptest::UniqueName("lhsync-test-cc-");
  auto srv = std::make_unique<TestServer>();
  srv->greeting = {kHello, kStatus};
  REQUIRE(srv->Start(name));
  ControlClient c(Opts(name));
  c.Start();
  pages::PageModel m;
  REQUIRE(PollUntil(c, m, [&] { return m.status.received && !m.not_responding; }));
  srv->server.Stop();
  srv.reset();
  REQUIRE(PollUntil(c, m, [&] { return !c.connected() && m.not_responding; }));
  srv = std::make_unique<TestServer>();
  srv->greeting = {kHello, R"({"type":"status","t":1,"state":"searching"})"};
  REQUIRE(srv->Start(name));
  REQUIRE(PollUntil(c, m, [&] { return m.status.state == "searching"; }));
  CHECK_FALSE(m.not_responding);
  // A connection the stopping server still accepted counts too: one disconnect less than connects.
  ControlClient::Stats s = c.stats();
  CHECK(s.connects >= 2);
  CHECK(s.disconnects == s.connects - 1);
}

TEST_CASE("not_responding after the silence limit while connected") {
  std::string name = apptest::UniqueName("lhsync-test-cc-");
  TestServer srv;
  srv.greeting = {kHello, kStatus};
  REQUIRE(srv.Start(name));
  ControlClient::Options o = Opts(name);
  o.silence_s = 0.5;
  ControlClient c(o);
  c.Start();
  pages::PageModel m;
  REQUIRE(PollUntil(c, m, [&] { return m.status.received; }));
  CHECK_FALSE(m.not_responding);
  double t0 = platform::MonotonicSeconds();
  REQUIRE(PollUntil(c, m, [&] { return m.not_responding; }));
  CHECK(platform::MonotonicSeconds() - t0 >= 0.3);
  CHECK(c.connected());
  srv.server.Broadcast(kStatus);
  REQUIRE(PollUntil(c, m, [&] { return !m.not_responding; }));
}

TEST_CASE("no server: not_responding, attempts continue") {
  std::string name = apptest::UniqueName("lhsync-test-cc-");
  ControlClient c(Opts(name));
  c.Start();
  pages::PageModel m;
  c.Poll(m);
  CHECK(m.not_responding);
  platform::SleepMs(500);
  TestServer srv;
  srv.greeting = {kHello};
  REQUIRE(srv.Start(name));
  REQUIRE(PollUntil(c, m, [&] { return m.service_version == "2.0.0"; }));
}
