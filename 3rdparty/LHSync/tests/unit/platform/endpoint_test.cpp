#include <condition_variable>
#include <mutex>
#include <random>
#include <string>
#include <vector>

#include "platform/clock.h"
#include "platform/endpoint.h"
#include "platform/process.h"
#include "third_party/doctest/doctest.h"

using namespace lhsync::platform;

namespace {

std::string UniqueEndpoint() {
  std::random_device rd;
  return "lhsync-test-ep-" + std::to_string((long long)CurrentPid()) + "-" + std::to_string(rd() % 1000000u);
}

// Records the server's callbacks; echoes every line as "echo <line>".
struct Recorder : EndpointServer::Handler {
  EndpointServer *server = nullptr;
  bool echo = true;
  std::mutex m;
  std::condition_variable cv;
  std::vector<EndpointServer::ClientId> connected;
  std::vector<std::pair<EndpointServer::ClientId, std::string>> lines;
  std::vector<std::pair<EndpointServer::ClientId, EndpointDrop>> drops;

  void OnConnect(EndpointServer::ClientId id) override {
    std::lock_guard<std::mutex> g(m);
    connected.push_back(id);
    cv.notify_all();
  }
  void OnLine(EndpointServer::ClientId id, const std::string &line) override {
    {
      std::lock_guard<std::mutex> g(m);
      lines.push_back({id, line});
      cv.notify_all();
    }
    if (echo) server->Send(id, "echo " + line);
  }
  void OnDisconnect(EndpointServer::ClientId id, EndpointDrop why) override {
    std::lock_guard<std::mutex> g(m);
    drops.push_back({id, why});
    cv.notify_all();
  }
  template <class P>
  bool WaitFor(P pred, double timeout_s = 5.0) {
    std::unique_lock<std::mutex> g(m);
    return cv.wait_for(g, std::chrono::milliseconds((int)(timeout_s * 1000)), pred);
  }
};

}  // namespace

TEST_CASE("endpoint: two clients exchange lines, a third is refused") {
  std::string name = UniqueEndpoint();
  Recorder rec;
  EndpointServer server(2);
  rec.server = &server;
  std::string err;
  bool in_use = true;
  REQUIRE_MESSAGE(server.Start(name, &rec, &in_use, &err), err);
  CHECK(!in_use);

  EndpointServer second;
  Recorder rec2;
  CHECK(!second.Start(name, &rec2, &in_use, &err));
  CHECK(in_use);

  EndpointClient a, b;
  REQUIRE_MESSAGE(a.Connect(name, 3.0, &err), err);
  REQUIRE(rec.WaitFor([&] { return rec.connected.size() == 1; }));
  REQUIRE_MESSAGE(b.Connect(name, 3.0, &err), err);
  REQUIRE(rec.WaitFor([&] { return rec.connected.size() == 2; }));
  CHECK(server.client_count() == 2);

  REQUIRE(a.SendLine("{\"cmd\":\"realign\"}", 2.0));
  REQUIRE(b.SendLine("{\"cmd\":\"status\"}\r", 2.0));
  std::string line;
  REQUIRE(a.ReadLine(line, 3.0) == 1);
  CHECK(line == "echo {\"cmd\":\"realign\"}");
  REQUIRE(b.ReadLine(line, 3.0) == 1);
  CHECK(line == "echo {\"cmd\":\"status\"}");
  CHECK(a.ReadLine(line, 0.05) == 0);

  server.Broadcast("{\"status\":1}");
  REQUIRE(a.ReadLine(line, 3.0) == 1);
  CHECK(line == "{\"status\":1}");
  REQUIRE(b.ReadLine(line, 3.0) == 1);
  CHECK(line == "{\"status\":1}");

  // Several lines in one write arrive as separate lines.
  REQUIRE(a.SendLine("one\ntwo\nthree", 2.0));
  REQUIRE(rec.WaitFor([&] { return rec.lines.size() == 5; }));
  CHECK(rec.lines[2].second == "one");
  CHECK(rec.lines[4].second == "three");
  for (const char *want : {"echo one", "echo two", "echo three"}) {
    REQUIRE(a.ReadLine(line, 3.0) == 1);
    CHECK(line == want);
  }

  EndpointClient c;
  bool connected = c.Connect(name, 3.0, &err);
  if (connected) CHECK(c.ReadLine(line, 5.0) == -1);
  double end = MonotonicSeconds() + 5.0;
  while (server.refused_count() == 0 && MonotonicSeconds() < end) SleepMs(10);
  CHECK(server.refused_count() == 1);
  CHECK(server.client_count() == 2);

  // The two clients still work.
  REQUIRE(b.SendLine("ping", 2.0));
  REQUIRE(b.ReadLine(line, 3.0) == 1);
  CHECK(line == "echo ping");

  // A closed client is reported.
  a.Close();
  REQUIRE(rec.WaitFor([&] { return rec.drops.size() == 1; }));
  CHECK(rec.drops[0].first == rec.connected[0]);
  CHECK(rec.drops[0].second == EndpointDrop::kClosed);

  // With a free place, a new client is accepted.
  EndpointClient d;
  REQUIRE(d.Connect(name, 3.0, &err));
  REQUIRE(rec.WaitFor([&] { return rec.connected.size() == 3; }));
  CHECK(rec.connected[2] == 3);

  server.Disconnect(rec.connected[1]);
  REQUIRE(rec.WaitFor([&] { return rec.drops.size() == 2; }));
  CHECK(rec.drops[1].second == EndpointDrop::kByServer);
  CHECK(b.ReadLine(line, 3.0) == -1);

  server.Stop();
  REQUIRE(rec.drops.size() == 3);
  CHECK(rec.drops[2].second == EndpointDrop::kStopped);
  CHECK(d.ReadLine(line, 3.0) == -1);

  // The name is free again after Stop.
  EndpointServer again;
  CHECK(again.Start(name, &rec2, &in_use, &err));
}

TEST_CASE("endpoint: a client that stops reading is dropped after 1 MB") {
  std::string name = UniqueEndpoint();
  Recorder rec;
  rec.echo = false;
  EndpointServer server(4, 1 << 20);
  rec.server = &server;
  std::string err;
  REQUIRE_MESSAGE(server.Start(name, &rec, nullptr, &err), err);

  EndpointClient reader, idle;
  REQUIRE(reader.Connect(name, 3.0, &err));
  REQUIRE(rec.WaitFor([&] { return rec.connected.size() == 1; }));
  REQUIRE(idle.Connect(name, 3.0, &err));
  REQUIRE(rec.WaitFor([&] { return rec.connected.size() == 2; }));
  auto reader_id = rec.connected[0], idle_id = rec.connected[1];

  std::string payload(1023, 's');
  bool refused = false;
  size_t sent = 0;
  std::string line;
  for (int i = 0; i < 16384 && !refused; i++) {
    refused = !server.Send(idle_id, payload);
    if (!refused) sent += 1024;
    if (i % 64 == 0) {
      server.Send(reader_id, "tick");
      CHECK(reader.ReadLine(line, 3.0) == 1);
    }
  }
  CHECK(refused);
  CHECK(sent >= (size_t)(1 << 20));
  REQUIRE(rec.WaitFor([&] { return !rec.drops.empty(); }));
  CHECK(rec.drops[0].first == idle_id);
  CHECK(rec.drops[0].second == EndpointDrop::kBehind);
  CHECK(!server.Send(idle_id, "x"));

  // The reading client stays connected.
  CHECK(server.Send(reader_id, "still here"));
  REQUIRE(reader.ReadLine(line, 3.0) == 1);
  CHECK(line == "still here");
  CHECK(server.client_count() == 1);
}

TEST_CASE("endpoint: client without server") {
  EndpointClient c;
  std::string err;
  CHECK(!c.Connect(UniqueEndpoint(), 0.2, &err));
  CHECK(!err.empty());
  CHECK(!c.is_connected());
  std::string line;
  CHECK(c.ReadLine(line, 0.01) == -1);
  CHECK(!c.SendLine("x", 0.01));
#ifdef _WIN32
  CHECK(ControlEndpointName() == "LHSync");
#else
  CHECK(ControlEndpointName().compare(0, 7, "lhsync-") == 0);
#endif
}
