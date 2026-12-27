// Receivers and stations from openhouse's local telemetry: 127.0.0.1, one JSON object per line.
#pragma once
#include <condition_variable>
#include <map>
#include <mutex>
#include <string>
#include <thread>

#include "core/room/station.h"

namespace lhsync {
namespace monado {

struct OpenhouseState {
  // Device serial -> the serial of the receiver it is on. A slot whose device answers goes first.
  std::map<std::string, std::string> receivers;
  struct Station {
    Generation generation = Generation::Unknown;
    int channel = 0;  // 0: not known
  };
  std::map<std::string, Station> stations;  // by serial, "LHB-..."
};

// The state of one "state" line. false: another line.
bool ParseOpenhouseState(const std::string &line, OpenhouseState *out);

// LH_TELEMETRY_PORT, as openhouse reads it, without it 36840; 0: off.
int DefaultOpenhousePort();
// Its folder of device configs, <serial>.json each: $XDG_CONFIG_HOME/lh/preinit; "" without a home folder.
std::string DefaultOpenhousePreinitDir();

// Asks on its own thread, which starts at the first Get. The driver sends its state 20 times a second to whoever is
// connected, so this takes one and hangs up.
class OpenhouseTelemetry {
 public:
  static constexpr double kAskEveryS = 5;
  static constexpr double kTimeoutS = 2;

  explicit OpenhouseTelemetry(int port) : port_(port) {}
  ~OpenhouseTelemetry();
  OpenhouseTelemetry(const OpenhouseTelemetry &) = delete;
  OpenhouseTelemetry &operator=(const OpenhouseTelemetry &) = delete;

  // What the last answer said; empty without openhouse. Never waits.
  OpenhouseState Get();

 private:
  void Run();
  bool Ask(OpenhouseState *out);

  const int port_;
  std::mutex m_;
  std::condition_variable wake_;
  std::thread thread_;
  bool stop_ = false;
  OpenhouseState last_;
};

}  // namespace monado
}  // namespace lhsync
