// Discovery query of the headset setup's check: "QLHS?" to UDP 47281, replies "QLHS 1 <serial> <tcp port>
// <model> <idle|capturing> [key=value ...]".
#pragma once
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace lhsync {
namespace setup {

constexpr uint16_t kDiscoveryPort = 47281;

struct DiscoveryReply {
  std::string serial;
  int tcp_port = 0;
  std::string model;  // '_' replaced by ' '
  std::string state;  // idle, capturing
  std::string part;   // part=<version>; empty when absent
};

// false when the text is no discovery reply.
bool ParseDiscoveryReply(const std::string &text, DiscoveryReply &out);

struct ProbeResult {
  bool answered = false;  // a reply with part equal to want_part arrived
  bool any_reply = false; // any discovery reply arrived
  std::string address;    // sender of the matching reply, dotted quad
};

// Sends "QLHS?" to each target address every resend_s until a reply with part == want_part arrives, duration_s passes
// or cancel() returns true.
ProbeResult Probe(const std::vector<uint32_t> &targets, uint16_t port, const std::string &want_part,
                  double duration_s, const std::function<bool()> &cancel = nullptr, double resend_s = 1.0);

// Directed broadcast addresses of the interfaces that are up, without loopback; 255.255.255.255 when there is none.
std::vector<uint32_t> BroadcastTargets();

}  // namespace setup
}  // namespace lhsync
