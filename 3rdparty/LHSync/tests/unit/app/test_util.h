// Helpers of the app tests: waiting, unique names, a test endpoint server, a local HTTP server.
#pragma once
#include <atomic>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <random>
#include <string>
#include <thread>
#include <vector>

#include "platform/clock.h"
#include "platform/endpoint.h"
#include "platform/net.h"
#include "platform/process.h"
#include "third_party/doctest/doctest.h"

namespace apptest {

using namespace lhsync;

inline bool WaitUntil(const std::function<bool()> &cond, double timeout_s = 10) {
  double end = platform::MonotonicSeconds() + timeout_s;
  while (platform::MonotonicSeconds() < end) {
    if (cond()) return true;
    platform::SleepMs(5);
  }
  return cond();
}

inline std::string UniqueName(const char *prefix) {
  std::random_device rd;
  return std::string(prefix) + std::to_string((long long)platform::CurrentPid()) + "-" +
         std::to_string(rd() % 1000000u);
}

// Endpoint server that sends `greeting` lines to each new client and records received lines.
struct TestServer : platform::EndpointServer::Handler {
  platform::EndpointServer server{4, 4u << 20};
  std::mutex mu;
  std::vector<std::string> greeting;
  std::vector<std::string> lines;
  int connects = 0;
  std::function<void(platform::EndpointServer::ClientId, const std::string &)> on_line;

  bool Start(const std::string &name) { return server.Start(name, this); }
  void OnConnect(platform::EndpointServer::ClientId id) override {
    std::vector<std::string> g;
    {
      std::lock_guard<std::mutex> lock(mu);
      connects++;
      g = greeting;
    }
    for (auto &l : g) server.Send(id, l);
  }
  void OnLine(platform::EndpointServer::ClientId id, const std::string &line) override {
    {
      std::lock_guard<std::mutex> lock(mu);
      lines.push_back(line);
    }
    if (on_line) on_line(id, line);
  }
  int Connects() {
    std::lock_guard<std::mutex> lock(mu);
    return connects;
  }
  std::vector<std::string> Lines() {
    std::lock_guard<std::mutex> lock(mu);
    return lines;
  }
};

// HTTP/1.1 server on 127.0.0.1 that answers every request with one status and body and records the requests.
struct HttpServer {
  platform::TcpListener l;
  std::atomic<bool> stop{false};
  std::thread t;
  std::mutex mu;
  std::vector<std::string> requests;
  int status;
  std::string body;

  HttpServer(int status_code, std::string response_body) : status(status_code), body(std::move(response_body)) {
    REQUIRE(l.Listen(platform::kIpv4Loopback, 0));
    t = std::thread([this] {
      while (!stop) {
        platform::TcpStream s;
        if (!l.Accept(s, 0.05)) continue;
        std::string req;
        char buf[1024];
        while (req.find("\r\n\r\n") == std::string::npos) {
          int n = s.Read(buf, sizeof buf, 2.0);
          if (n <= 0) break;
          req.append(buf, (size_t)n);
        }
        {
          std::lock_guard<std::mutex> lock(mu);
          requests.push_back(req);
        }
        std::string head = "HTTP/1.1 " + std::to_string(status) + (status == 200 ? " OK" : " Not Found") +
                           "\r\nContent-Type: application/json\r\nContent-Length: " + std::to_string(body.size()) +
                           "\r\nConnection: close\r\n\r\n";
        s.WriteAll(head + body, 2.0);
      }
    });
  }
  ~HttpServer() {
    stop = true;
    t.join();
  }
  std::string Base() const { return "http://127.0.0.1:" + std::to_string(l.port()); }
  std::vector<std::string> Requests() {
    std::lock_guard<std::mutex> lock(mu);
    return requests;
  }
};

}  // namespace apptest
