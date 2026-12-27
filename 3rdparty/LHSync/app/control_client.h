// Client of the service's control endpoint (newline-delimited JSON).
#pragma once
#include <atomic>
#include <cstdint>
#include <deque>
#include <map>
#include <mutex>
#include <string>
#include <thread>

#include "app/pages/command.h"
#include "app/pages/model.h"

namespace lhsync {

class ControlClient {
 public:
  struct Options {
    std::string endpoint;               // platform::ControlEndpointName() in the app
    double retry_s = 1.0;               // s between connection attempts
    double silence_s = 3.0;             // s without a line until not_responding
    size_t max_line_bytes = 1 << 20;    // longer lines are dropped
  };
  struct Stats {
    uint64_t lines = 0;           // lines applied
    uint64_t dropped_long = 0;    // lines over max_line_bytes
    uint64_t dropped_invalid = 0; // lines that are no JSON object
    uint64_t connects = 0;        // connections opened
    uint64_t disconnects = 0;     // connections lost
    uint64_t sent = 0;            // command lines written
  };

  explicit ControlClient(Options options);
  ~ControlClient();  // Stop()
  ControlClient(const ControlClient &) = delete;
  ControlClient &operator=(const ControlClient &) = delete;

  void Start();
  void Stop();

  // UI thread: applies the received lines to m and sets m.not_responding. true when m changed.
  bool Poll(pages::PageModel &m);
  // UI thread: queues a service command with the next id (1, 2, 3, ...).
  int Send(const pages::Command &c);

  bool connected() const { return connected_.load(); }
  Stats stats() const;

 private:
  void Run();
  void Push(std::string line);

  Options opt_;
  std::thread thread_;
  std::atomic<bool> stop_{false};
  std::atomic<bool> connected_{false};

  mutable std::mutex mu_;
  std::deque<std::string> in_;    // received lines, valid JSON objects
  std::deque<std::string> out_;   // command lines to write
  std::map<int, std::string> pending_;  // command id -> command name, until its reply
  Stats stats_;
  double last_line_s_ = -1;       // monotonic time of the last line; -1 before the first
  bool was_connected_ = false;

  int next_id_ = 1;
  double last_t_ = 0;  // service time of the last message
};

// The event message of a failed command reply, as the service would write it.
std::string CommandFailedEvent(double t, const std::string &cmd, const std::string &error);

}  // namespace lhsync
