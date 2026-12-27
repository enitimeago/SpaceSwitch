// headsets/common/peers.c on made-up /proc/net tables. Addresses: 192.168.0.0/16, 10.0.0.0/8.
#include <cstdint>
#include <cstdio>
#include <string>

#include "headsets/common/peers.h"
#include "third_party/doctest/doctest.h"

namespace {

const char *kHeader =
    "  sl  local_address rem_address   st tx_queue rx_queue tr tm->when retrnsmt   uid  timeout inode\n";

// One table row in the form of /proc/net/tcp; addresses as the machine word of the s_addr form.
std::string Row(int n, uint32_t local, unsigned lport, uint32_t remote, unsigned rport, unsigned state, unsigned uid,
                unsigned long inode) {
  char b[256];
  snprintf(b, sizeof b, "%4d: %08X:%04X %08X:%04X %02X 00000000:00000000 00:00000000 00000000 %5u        0 %lu 1 "
                        "0000000000000000 20 4 30 10 -1\n",
           n, (unsigned)local, lport, (unsigned)remote, rport, state, uid, inode);
  return b;
}

std::string Row6(int n, uint32_t remote, unsigned rport, unsigned state) {
  char b[256];
  snprintf(b, sizeof b, "%4d: 0000000000000000FFFF00000100A8C0:A000 0000000000000000FFFF0000%08X:%04X %02X "
                        "00000000:00000000 00:00000000 00000000 10010        0 777 1 0000000000000000 20 4 30 10 -1\n",
           n, (unsigned)remote, rport, state);
  return b;
}

struct Fixture {
  pr_net nets[2];
  Fixture() {
    nets[0] = {pr_addr(192, 168, 0, 10), pr_addr(255, 255, 255, 0)};
    nets[1] = {pr_addr(10, 1, 0, 5), pr_addr(255, 255, 0, 0)};
  }
  std::string Scan(const std::string &table, int v6 = 0, const unsigned long *skip = nullptr, int ns = 0) {
    uint32_t got[PR_MAX_PEERS];
    int n = 0;
    pr_scan_table(table.c_str(), v6, nets, 2, skip, ns, 47280, 47281, got, &n, PR_MAX_PEERS);
    char b[256];
    REQUIRE(pr_format(b, sizeof b, got, n) > 0);
    return b;
  }
};

}  // namespace

TEST_CASE("peers: address form and subnet test") {
  uint32_t a = pr_addr(192, 168, 0, 20);
  const unsigned char *p = reinterpret_cast<const unsigned char *>(&a);
  CHECK(p[0] == 192);
  CHECK(p[3] == 20);
  pr_net nets[1] = {{pr_addr(192, 168, 0, 10), pr_addr(255, 255, 255, 0)}};
  CHECK(pr_on_link(pr_addr(192, 168, 0, 200), nets, 1));
  CHECK(pr_on_link(pr_addr(192, 168, 0, 10), nets, 1));
  CHECK_FALSE(pr_on_link(pr_addr(192, 168, 1, 20), nets, 1));
  CHECK_FALSE(pr_on_link(pr_addr(10, 0, 0, 1), nets, 0));
}

TEST_CASE("peers: quiet ports") {
  CHECK(pr_quiet_port(47280, 50000, 47280, 47281));
  CHECK(pr_quiet_port(47281, 50000, 47280, 47281));
  CHECK(pr_quiet_port(22, 50000, 47280, 47281));
  CHECK(pr_quiet_port(5555, 50000, 47280, 47281));
  CHECK(pr_quiet_port(40000, 53, 47280, 47281));
  CHECK(pr_quiet_port(40000, 8009, 47280, 47281));
  CHECK(pr_quiet_port(1716, 40000, 47280, 47281));
  CHECK(pr_quiet_port(40000, 1764, 47280, 47281));
  CHECK_FALSE(pr_quiet_port(40000, 9757, 47280, 47281));
  CHECK_FALSE(pr_quiet_port(40000, 1713, 47280, 47281));
}

TEST_CASE("peers: established connections on a local subnet") {
  Fixture f;
  uint32_t me = pr_addr(192, 168, 0, 10), pc = pr_addr(192, 168, 0, 20), web = pr_addr(203, 0, 113, 7);
  std::string t = kHeader;
  t += Row(0, me, 40000, pc, 9757, 0x01, 10010, 1001);                      // streamer: a peer
  t += Row(1, me, 40001, web, 443, 0x01, 10010, 1002);                      // internet: off-link
  t += Row(2, me, 40002, pr_addr(192, 168, 0, 30), 9000, 0x0A, 10010, 1003);  // listening: state 0A
  t += Row(3, me, 40003, pc, 9758, 0x01, 10010, 1004);                      // same address once
  t += Row(4, pr_addr(10, 1, 0, 5), 40004, pr_addr(10, 1, 7, 9), 6000, 0x01, 10010, 1005);  // second interface
  CHECK(f.Scan(t) == "192.168.0.20,10.1.7.9");
}

TEST_CASE("peers: sockets that are not peers") {
  Fixture f;
  uint32_t me = pr_addr(192, 168, 0, 10), pc = pr_addr(192, 168, 0, 20);
  std::string t = kHeader;
  t += Row(0, me, 47280, pc, 50000, 0x01, 0, 2001);                      // lhsyncd's own link
  t += Row(1, me, 5555, pc, 50001, 0x01, 0, 2002);                       // adb over Wi-Fi
  t += Row(2, me, 40000, pc, 50002, 0x01, PR_ANDROID_SHELL_UID, 2003);   // adbd's user
  t += Row(3, me, 40001, pc, 50003, 0x01, 0, 2004);                      // inode of an ssh daemon
  t += Row(4, me, 40002, me, 50004, 0x01, 0, 2005);                      // own address
  t += Row(5, me, 40003, pc, 53, 0x01, 0, 2006);                         // DNS
  unsigned long skip[1] = {2004};
  CHECK(f.Scan(t, 0, skip, 1) == "-");
}

TEST_CASE("peers: IPv6 tables count IPv4-mapped addresses only") {
  Fixture f;
  std::string t = kHeader;
  t += Row6(0, pr_addr(192, 168, 0, 21), 9757, 0x01);
  t += "   1: 00000000000000000000000000000000:1F90 20010DB8000000000000000000000001:C350 01 00000000:00000000 "
       "00:00000000 00000000 10010        0 778 1 0000000000000000 20 4 30 10 -1\n";
  CHECK(f.Scan(t, 1) == "192.168.0.21");
}

TEST_CASE("peers: at most PR_MAX_PEERS, malformed rows skipped") {
  Fixture f;
  std::string t = kHeader;
  t += "garbage line\n";
  for (int i = 0; i < 20; i++) t += Row(i, pr_addr(192, 168, 0, 10), 40000 + i, pr_addr(192, 168, 0, 100 + i), 9000, 1, 0, 3000 + i);
  uint32_t got[PR_MAX_PEERS];
  int n = 0;
  pr_scan_table(t.c_str(), 0, f.nets, 2, nullptr, 0, 47280, 47281, got, &n, PR_MAX_PEERS);
  CHECK(n == PR_MAX_PEERS);
}

TEST_CASE("peers: list format") {
  uint32_t a[2] = {pr_addr(192, 168, 0, 20), pr_addr(10, 0, 0, 1)};
  char b[64];
  CHECK(pr_format(b, sizeof b, a, 2) == 21);
  CHECK(std::string(b) == "192.168.0.20,10.0.0.1");
  CHECK(pr_format(b, sizeof b, a, 0) == 1);
  CHECK(std::string(b) == "-");
  CHECK(pr_format(b, 10, a, 2) == -1);
}
