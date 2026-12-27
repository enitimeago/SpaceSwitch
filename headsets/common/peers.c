/* On-link peers of the headset and the subnets of its interfaces. */
#if defined(__linux__)
#define _GNU_SOURCE
#endif
#include "peers.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

uint32_t pr_addr(unsigned a, unsigned b, unsigned c, unsigned d) {
  unsigned char bytes[4] = {(unsigned char)a, (unsigned char)b, (unsigned char)c, (unsigned char)d};
  uint32_t r;
  memcpy(&r, bytes, 4);
  return r;
}

int pr_on_link(uint32_t a, const struct pr_net *nets, int n) {
  for (int i = 0; i < n; i++)
    if ((a & nets[i].mask) == (nets[i].addr & nets[i].mask)) return 1;
  return 0;
}

int pr_quiet_port(unsigned local, unsigned remote, unsigned tcp_port, unsigned udp_port) {
  static const unsigned l[] = {22, 5555},
                        r[] = {22, 53, 67, 68, 123, 1900, 5353, 5555, 8008, 8009, 8443};
  if (local == tcp_port || local == udp_port) return 1;
  for (size_t i = 0; i < sizeof l / sizeof *l; i++)
    if (local == l[i]) return 1;
  for (size_t i = 0; i < sizeof r / sizeof *r; i++)
    if (remote == r[i]) return 1;
  return (local >= 1714 && local <= 1764) || (remote >= 1714 && remote <= 1764);
}

/* One table row: " <n>: <local hex>:<port> <remote hex>:<port> <state> <tx:rx> <tr:when> <retrnsmt> <uid> <timeout>
 * <inode> ...". */
static int parse_row(const char *line, char *la, char *ra, unsigned *lp, unsigned *rp, unsigned *st, unsigned *uid,
                     unsigned long *ino) {
  return sscanf(line, " %*u: %39[0-9A-Fa-f]:%x %39[0-9A-Fa-f]:%x %x %*s %*s %*s %u %*u %lu", la, lp, ra, rp, st, uid,
                ino) == 7;
}

void pr_scan_table(const char *text, int v6, const struct pr_net *nets, int nn, const unsigned long *skip, int ns,
                   unsigned tcp_port, unsigned udp_port, uint32_t *out, int *no, int max) {
  const char *p = text ? strchr(text, '\n') : NULL; /* past the header line */
  while (p && *no < max) {
    p++;
    const char *e = strchr(p, '\n');
    size_t len = e ? (size_t)(e - p) : strlen(p);
    char line[512];
    if (len >= sizeof line) len = sizeof line - 1;
    memcpy(line, p, len);
    line[len] = 0;
    p = e;
    char la[40], ra[40];
    unsigned lp, rp, st, uid;
    unsigned long ino;
    if (!parse_row(line, la, ra, &lp, &rp, &st, &uid, &ino)) continue;
    if (st != 1 || uid == PR_ANDROID_SHELL_UID || pr_quiet_port(lp, rp, tcp_port, udp_port)) continue;
    int skipped = 0;
    for (int i = 0; i < ns && !skipped; i++) skipped = skip[i] == ino;
    if (skipped) continue;
    uint32_t r;
    if (!v6) {
      if (strlen(ra) != 8) continue;
      r = (uint32_t)strtoul(ra, NULL, 16);
    } else {
      if (strlen(ra) != 32 || strncmp(ra, "0000000000000000FFFF0000", 24)) continue;
      r = (uint32_t)strtoul(ra + 24, NULL, 16);
    }
    int on = 0;
    for (int i = 0; i < nn; i++)
      if ((r & nets[i].mask) == (nets[i].addr & nets[i].mask) && r != nets[i].addr) on = 1;
    for (int i = 0; on && i < *no; i++)
      if (out[i] == r) on = 0;
    if (on) out[(*no)++] = r;
  }
}

int pr_format(char *b, size_t n, const uint32_t *addrs, int count) {
  size_t o = 0;
  if (!n) return -1;
  b[0] = 0;
  for (int i = 0; i < count; i++) {
    unsigned char a[4];
    memcpy(a, &addrs[i], 4);
    int k = snprintf(b + o, n - o, "%s%u.%u.%u.%u", o ? "," : "", a[0], a[1], a[2], a[3]);
    if (k < 0 || (size_t)k >= n - o) return -1;
    o += (size_t)k;
  }
  if (!o) {
    if (n < 2) return -1;
    strcpy(b, "-");
    o = 1;
  }
  return (int)o;
}

#if defined(__linux__)
#include <dirent.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <unistd.h>

#define PR_MAX_SKIP 512

int pr_interfaces(struct pr_net *out, int max, int for_peers) {
  int n = 0;
  struct ifaddrs *ifs = NULL;
  if (getifaddrs(&ifs)) return 0;
  for (struct ifaddrs *i = ifs; i && n < max; i = i->ifa_next) {
    if (!i->ifa_addr || !i->ifa_netmask || i->ifa_addr->sa_family != AF_INET) continue;
    if (!(i->ifa_flags & IFF_UP)) continue;
    if (for_peers && (i->ifa_flags & IFF_LOOPBACK)) continue;
    if (for_peers && i->ifa_name && !strncmp(i->ifa_name, "p2p", 3)) continue;
    uint32_t a = ((struct sockaddr_in *)i->ifa_addr)->sin_addr.s_addr;
    uint32_t m = ((struct sockaddr_in *)i->ifa_netmask)->sin_addr.s_addr;
    if (m) {
      out[n].addr = a;
      out[n].mask = m;
      n++;
    }
  }
  freeifaddrs(ifs);
  return n;
}

/* Socket inodes held by adbd, sshd* and dropbear. */
static int tool_sockets(unsigned long *out, int max) {
  int n = 0;
  DIR *proc = opendir("/proc");
  if (!proc) return 0;
  struct dirent *e;
  while (n < max && (e = readdir(proc))) {
    if (e->d_name[0] < '1' || e->d_name[0] > '9') continue;
    char path[300], comm[32] = "";
    snprintf(path, sizeof path, "/proc/%s/comm", e->d_name);
    FILE *f = fopen(path, "r");
    if (!f) continue;
    if (!fgets(comm, sizeof comm, f)) comm[0] = 0;
    fclose(f);
    comm[strcspn(comm, "\n")] = 0;
    if (strcmp(comm, "adbd") && strncmp(comm, "sshd", 4) && strcmp(comm, "dropbear")) continue;
    snprintf(path, sizeof path, "/proc/%s/fd", e->d_name);
    DIR *fds = opendir(path);
    if (!fds) continue;
    struct dirent *d;
    while (n < max && (d = readdir(fds))) {
      char fp[600], link[64];
      snprintf(fp, sizeof fp, "%s/%s", path, d->d_name);
      ssize_t k = readlink(fp, link, sizeof link - 1);
      if (k <= 0) continue;
      link[k] = 0;
      unsigned long ino;
      if (sscanf(link, "socket:[%lu]", &ino) == 1) out[n++] = ino;
    }
    closedir(fds);
  }
  closedir(proc);
  return n;
}

/* A whole file, NUL-terminated (malloc'd), or NULL. */
static char *read_text(const char *path) {
  FILE *f = fopen(path, "r");
  if (!f) return NULL;
  size_t cap = 1 << 14, n = 0;
  char *b = malloc(cap);
  for (size_t r; b && (r = fread(b + n, 1, cap - n - 1, f)) > 0;) {
    n += r;
    if (n == cap - 1) {
      char *nb = realloc(b, cap *= 2);
      if (!nb) free(b);
      b = nb;
    }
  }
  fclose(f);
  if (b) b[n] = 0;
  return b;
}

void pr_peers(char *b, size_t n, unsigned tcp_port, unsigned udp_port) {
  static const char *const tables[4] = {"/proc/net/tcp", "/proc/net/tcp6", "/proc/net/udp", "/proc/net/udp6"};
  static unsigned long skip[PR_MAX_SKIP];
  struct pr_net nets[PR_MAX_NETS];
  int nn = pr_interfaces(nets, PR_MAX_NETS, 1), ns = tool_sockets(skip, PR_MAX_SKIP);
  uint32_t got[PR_MAX_PEERS];
  int ng = 0;
  for (int i = 0; i < 4; i++) {
    char *text = read_text(tables[i]);
    pr_scan_table(text, i % 2, nets, nn, skip, ns, tcp_port, udp_port, got, &ng, PR_MAX_PEERS);
    free(text);
  }
  if (pr_format(b, n, got, ng) < 0 && n > 1) strcpy(b, "-");
}
#endif
