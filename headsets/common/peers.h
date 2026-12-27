/* On-link peers of the headset and the subnets of its interfaces. */
#ifndef LHSYNC_HEADSETS_COMMON_PEERS_H
#define LHSYNC_HEADSETS_COMMON_PEERS_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define PR_MAX_PEERS 12
#define PR_MAX_NETS 16
#define PR_ANDROID_SHELL_UID 2000 /* uid of adbd's sockets on Android */

struct pr_net {
  uint32_t addr; /* the interface's address */
  uint32_t mask;
};

/* The address a.b.c.d. */
uint32_t pr_addr(unsigned a, unsigned b, unsigned c, unsigned d);

/* 1 when a lies on the subnet of one of the n nets. */
int pr_on_link(uint32_t a, const struct pr_net *nets, int n);

/* 1 for sockets that are not peers. */
int pr_quiet_port(unsigned local, unsigned remote, unsigned tcp_port, unsigned udp_port);

/* Adds the peers of one table to out (count *no, at most max), skipping addresses already in out. */
void pr_scan_table(const char *text, int v6, const struct pr_net *nets, int nn, const unsigned long *skip, int ns,
                   unsigned tcp_port, unsigned udp_port, uint32_t *out, int *no, int max);

/* "a.b.c.d,a.b.c.d,..." or "-" when count is 0. Returns the length, or -1 when the list does not fit in n bytes. */
int pr_format(char *b, size_t n, const uint32_t *addrs, int count);

#if defined(__linux__)
/* IPv4 nets of the interfaces that are up and have a netmask. */
int pr_interfaces(struct pr_net *out, int max, int for_peers);

/* The peers= value of this headset, at most n bytes. */
void pr_peers(char *b, size_t n, unsigned tcp_port, unsigned udp_port);
#endif

#ifdef __cplusplus
}
#endif

#endif
