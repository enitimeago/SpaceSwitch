#include "app/setup/probe.h"

#include <algorithm>
#include <cstdlib>

#include "core/util/strings.h"
#include "platform/clock.h"
#include "platform/net.h"

namespace lhsync {
namespace setup {

bool ParseDiscoveryReply(const std::string &text, DiscoveryReply &out) {
  std::string t = Trim(text);
  std::vector<std::string> w;
  for (const std::string &p : Split(t, ' '))
    if (!p.empty()) w.push_back(p);
  if (w.size() < 6 || w[0] != "QLHS" || w[1] != "1") return false;
  DiscoveryReply r;
  r.serial = w[2];
  r.tcp_port = atoi(w[3].c_str());
  if (r.tcp_port <= 0 || r.tcp_port > 65535) return false;
  r.model = w[4];
  std::replace(r.model.begin(), r.model.end(), '_', ' ');
  r.state = w[5];
  for (size_t i = 6; i < w.size(); i++) {
    size_t eq = w[i].find('=');
    if (eq == std::string::npos) continue;
    if (w[i].compare(0, eq, "part") == 0) r.part = w[i].substr(eq + 1);
  }
  out = r;
  return true;
}

ProbeResult Probe(const std::vector<uint32_t> &targets, uint16_t port, const std::string &want_part,
                  double duration_s, const std::function<bool()> &cancel, double resend_s) {
  ProbeResult res;
  platform::UdpSocket sock;
  if (!sock.Open(platform::kIpv4Any, 0, true)) return res;
  double end = platform::MonotonicSeconds() + duration_s;
  double next_send = 0;
  char buf[1500];
  while (platform::MonotonicSeconds() < end) {
    if (cancel && cancel()) break;
    double now = platform::MonotonicSeconds();
    if (now >= next_send) {
      for (uint32_t a : targets) sock.SendTo(a, port, "QLHS?");
      next_send = now + resend_s;
    }
    uint32_t from = 0;
    int n = sock.RecvFrom(buf, sizeof buf, 0.1, &from, nullptr);
    if (n <= 0) continue;
    DiscoveryReply r;
    if (!ParseDiscoveryReply(std::string(buf, (size_t)n), r)) continue;
    res.any_reply = true;
    if (!want_part.empty() && r.part == want_part) {
      res.answered = true;
      res.address = platform::Ipv4ToString(from);
      break;
    }
  }
  return res;
}

std::vector<uint32_t> BroadcastTargets() {
  std::vector<uint32_t> out;
  for (const platform::Ipv4Interface &i : platform::ListIpv4Interfaces()) {
    if (i.loopback || i.broadcast == 0) continue;
    if (std::find(out.begin(), out.end(), i.broadcast) == out.end()) out.push_back(i.broadcast);
  }
  if (out.empty()) out.push_back(platform::kIpv4Broadcast);
  return out;
}

}  // namespace setup
}  // namespace lhsync
