// Discovery of headset parts: link protocol 1, UDP.
#include <set>
#include <string>
#include <vector>

#include "core/link/protocol.h"
#include "platform/clock.h"
#include "platform/net.h"
#include "service/headset_link.h"

namespace lhsync {

std::vector<uint32_t> BroadcastAddresses() {
  std::vector<uint32_t> out;
  for (const platform::Ipv4Interface &i : platform::ListIpv4Interfaces()) {
    if (i.loopback || i.prefix_length < 1 || i.prefix_length > 30) continue;
    bool dup = false;
    for (uint32_t a : out) dup = dup || a == i.broadcast;
    if (!dup) out.push_back(i.broadcast);
  }
  out.push_back(platform::kIpv4Broadcast);
  return out;
}

std::vector<DiscoveryResult> Discover(const std::vector<DiscoveryTarget> &targets, double window_s) {
  std::vector<DiscoveryResult> out;
  platform::UdpSocket s;
  if (!s.Open(platform::kIpv4Any, 0, true)) return out;
  for (int round = 0; round < 2; round++)
    for (const DiscoveryTarget &t : targets) s.SendTo(t.addr, t.port, std::string(kDiscoveryRequest));
  std::set<std::string> seen;
  double until = platform::MonotonicSeconds() + window_s;
  char buf[1024];
  for (;;) {
    double left = until - platform::MonotonicSeconds();
    if (left <= 0) break;
    uint32_t from = 0;
    int n = s.RecvFrom(buf, sizeof buf - 1, left, &from, nullptr);
    if (n < 0) continue;
    if (n == 0) break;
    DiscoveryResult r;
    r.from = from;
    if (!ParseDiscoveryReply(std::string(buf, (size_t)n), r.reply) || r.reply.version != kLinkVersion) continue;
    if (!seen.insert(r.reply.serial).second) continue;
    out.push_back(r);
  }
  return out;
}

}  // namespace lhsync
