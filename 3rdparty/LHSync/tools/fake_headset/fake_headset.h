// FakeHeadset: a headset part on loopback that speaks link protocol 1 as headsets/common/lhsyncd.c does.
#pragma once
#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "platform/net.h"

namespace lhsync {
namespace fakeheadset {

struct FakeHeadsetConfig {
  std::string serial = "1WMHH000000001";
  std::string model;         // "" sends "-" in the discovery reply and no model= field
  std::string fw = "test", module = "test";
  std::string part, codename;
  bool update = false;       // the hello says update=1
  int input = -1;            // the hello's input= field; -1: none
  std::string nonce;         // the hello's nonce= field (32 hex digits), the connection's first nonce; "" : none
  std::string relay_key;     // 64 hex digits: relay lines are checked against it; "": every relay line is refused
  bool has_peers = false;
  std::vector<std::string> peers;
  std::string payload;       // calibration payload sent after the hello; "" sends none
  std::string payload_name = "test/calibration";
  bool answer_discovery = true;
  bool hello = true;
  std::string state = "idle";
  uint32_t address = platform::kIpv4Loopback;
};

class FakeHeadset {
 public:
  FakeHeadset() = default;
  ~FakeHeadset();  // Stop()
  FakeHeadset(const FakeHeadset &) = delete;
  FakeHeadset &operator=(const FakeHeadset &) = delete;

  // Binds a TCP listener and a UDP socket on free ports of cfg.address. false: *error holds the reason.
  bool Start(const FakeHeadsetConfig &cfg, std::string *error = nullptr);
  void Stop();
  uint16_t tcp_port() const { return tcp_port_; }
  uint16_t udp_port() const { return udp_port_; }

  // Headset CLOCK_MONOTONIC in ns at service-clock time pc (s). Default: (pc + 1000) s. Set before Start.
  void SetClock(std::function<int64_t(double pc)> clock) { clock_ = std::move(clock); }
  // Lines sent after each connect: (s after the connect, line without '\n'). Set before Start.
  void SetPlayback(std::vector<std::pair<double, std::string>> lines) { playback_ = std::move(lines); }
  // One line to the connected client ('\n' added). false when no client is connected.
  bool Send(const std::string &line);
  // Ends the current connection.
  void Drop() { drop_ = true; }

  int connections() const { return connections_; }
  int pings() const { return pings_; }
  int update_requests() const { return update_requests_; }  // "R update" lines received
  // Texts of the relay lines of the current connection whose code matched, the relay hello included.
  std::vector<std::string> relay_lines() const;
  int relay_refused() const { return relay_refused_; }  // relay hellos ("K") whose code did not match
  int relay_dropped() const { return relay_dropped_; }  // other relay lines whose code did not match
  // Makes nonce (32 hex digits) the connection's newest and sends "N <nonce>"; the newest before it stays valid.
  // false when no client is connected.
  bool NewNonce(const std::string &nonce);
  int discovery_requests() const { return discovery_requests_; }
  bool connected() const { return connected_; }
  double connected_at() const { return connected_at_; }  // s, service clock, of the last connect; < 0 none
  size_t lines_played() const { return played_; }

 private:
  FakeHeadsetConfig cfg_;
  platform::TcpListener listener_;
  platform::UdpSocket udp_;
  uint16_t tcp_port_ = 0, udp_port_ = 0;
  std::function<int64_t(double)> clock_;
  std::vector<std::pair<double, std::string>> playback_;
  std::thread tcp_thread_, udp_thread_;
  std::atomic<bool> run_{false}, drop_{false}, connected_{false};
  std::atomic<int> connections_{0}, pings_{0}, discovery_requests_{0}, update_requests_{0}, relay_refused_{0};
  std::atomic<int> relay_dropped_{0};
  // Relay state of the current connection; under relay_m_.
  mutable std::mutex relay_m_;
  std::vector<std::string> relay_lines_;
  std::string nonce_[2];       // the newest nonce, the one before it
  uint64_t relay_count_[2] = {0, 0};  // relay lines with a matching code under each nonce
  int nonces_ = 0;
  bool relay_proven_ = false;  // a "K" line matched
  std::atomic<double> connected_at_{-1};
  std::atomic<size_t> played_{0};
  std::mutex write_m_;
  platform::TcpStream *client_ = nullptr;  // under write_m_

  void UdpLoop();
  void TcpLoop();
  void Serve(platform::TcpStream &s);
  // A line that starts with K, M, X or D and a space: checked as lhsyncd checks it, recorded, and "K" answered.
  // false: write failure.
  bool RelayLine(platform::TcpStream &s, const std::string &line);
  bool Write(platform::TcpStream &s, const std::string &data);
};

}  // namespace fakeheadset
}  // namespace lhsync
