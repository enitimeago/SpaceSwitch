/* lhsyncd: the headset daemon of LHSync. */
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#if defined(__ANDROID__)
#include <sys/system_properties.h>
#endif

#include "headset.h"
#include "link_lines.h"
#include "peers.h"
#include "relay_lines.h"

#define TCP_PORT LL_TCP_PORT
#define UDP_PORT LL_UDP_PORT
#define MAXC 4
#define OUTCAP (8 << 20)       /* bytes queued per client at most */
#define SILENT_S 15            /* s without input from a client: disconnected */
#define IDLE_STOP_S 5          /* s without a client: the reader is stopped */
#define KILL_AFTER_S 3         /* s from SIGTERM to SIGKILL of the reader */
#define RETRY_S 5              /* s until a capture start is tried again */
#define PEERS_EVERY_S 1.0      /* s between peer scans */
#define RELAY_KEY_EVERY_S 1.0  /* s between looks at the relay key file */
#define RELAY_NONCE_EVERY_S 1.0 /* s between the nonces of a client; a relay line is taken under the last two */

static void logi(const char *fmt, ...) {
  char b[512];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(b, sizeof b, fmt, ap);
  va_end(ap);
  hs_log(b);
}

static double mono(void) {
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return t.tv_sec + t.tv_nsec / 1e9;
}

static long long mono_ns(void) {
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return (long long)t.tv_sec * 1000000000ll + t.tv_nsec;
}

/* ---------------------------------------------------------------- clients */
struct client {
  int fd;
  char *out;
  size_t olen;
  char in[1024];
  size_t ilen;
  double last_rx;
  struct rl_session relay; /* the connection's nonces and relay lines */
};
static struct client cl[MAXC];
static int ncl;

static const char *relay_path; /* the relay key file; NULL: the headset takes no controller relay */
static unsigned char relay_key[RL_KEY_BYTES];
static int relay_has_key;
static struct relay_file {
  int present; /* 1: the file exists; -1: not looked at yet */
  long long sec, nsec, size;
} relay_seen = {-1, 0, 0, 0}; /* the key file's state at the last read */
static int relay_owner = -1;           /* fd of the client whose relay lines go to the headset's runtime; -1 none */

static void cl_close(int i) {
  if (cl[i].fd == relay_owner) {
    relay_owner = -1;
    hs_relay_end();
  }
  close(cl[i].fd);
  free(cl[i].out);
  cl[i] = cl[--ncl];
  memset(&cl[ncl], 0, sizeof cl[ncl]);
}

static int cl_queue(struct client *c, const char *d, size_t n) {
  if (c->olen + n > OUTCAP) return -1;
  memcpy(c->out + c->olen, d, n);
  c->olen += n;
  return 0;
}

static void cl_flush(int i) {
  struct client *c = &cl[i];
  while (c->olen) {
    ssize_t n = send(c->fd, c->out, c->olen, MSG_DONTWAIT | MSG_NOSIGNAL);
    if (n <= 0) break;
    memmove(c->out, c->out + n, c->olen - n);
    c->olen -= n;
  }
}

static void broadcast(const char *d, size_t n) {
  for (int i = 0; i < ncl; i++)
    if (cl_queue(&cl[i], d, n)) {
      logi("client %d: more than %d bytes queued, disconnected", i, OUTCAP);
      cl_close(i--);
    }
}

/* One message line ("I ...", "W ...", "E ...") to the log and every client. */
static void say(const char *fmt, ...) {
  char b[512], line[520];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(b, sizeof b, fmt, ap);
  va_end(ap);
  logi("%s", b);
  int n = snprintf(line, sizeof line, "%s\n", b);
  if (n > 0) broadcast(line, (size_t)n < sizeof line ? (size_t)n : sizeof line - 1);
}

/* ---------------------------------------------------------------- device identity */
static char serial[128], model[128], fw[128], codename[128];
static struct ll_identity ident;

static void device_info(void) {
  hs_device_info(serial, model, fw, sizeof serial);
  if (!serial[0]) strcpy(serial, "unknown");
  if (!model[0]) strcpy(model, "headset");
#if defined(__ANDROID__)
  __system_property_get("ro.product.device", codename);
#endif
  ll_underscores(serial);
  ll_underscores(model);
  ll_underscores(fw);
  ll_underscores(codename);
  ident.serial = serial;
  ident.model = model;
  ident.fw = fw;
  ident.module = "v" LHSYNC_PART_VERSION;
  ident.part = LHSYNC_PART_VERSION;
  ident.codename = codename;
  ident.update = hs_updater() != NULL;
}

static char cameras_read[64]; /* the reader's last "U" line, "" before one */

/* The "C" line and its payload, or an "E" line when there is no calibration. */
static int send_calibration(struct client *c) {
  char h[300], *buf = NULL, name[256] = "";
  size_t got = 0;
  int n;
  if (hs_calibration(&buf, &got, name, sizeof name, cameras_read[0] ? cameras_read : NULL)) {
    n = ll_message(h, sizeof h, 'E', name);
    return n < 0 ? -1 : cl_queue(c, h, (size_t)n);
  }
  n = ll_calibration(h, sizeof h, got, name);
  int r = n < 0 || cl_queue(c, h, (size_t)n) || cl_queue(c, buf, got);
  free(buf);
  return r ? -1 : 0;
}

/* Gives the client a new nonce; the one before it stays valid until the next. Returns 1 on success. */
static int relay_new_nonce(struct client *c) {
  unsigned char n[RL_NONCE_BYTES];
  if (!rl_random(n, sizeof n)) return 0;
  rl_session_nonce(&c->relay, n);
  return 1;
}

/* The hello, with a first nonce when the headset holds a relay key, then the calibration. */
static int send_hello(struct client *c) {
  char h[720], nonce[2 * RL_NONCE_BYTES + 1] = "";
  int input = -1;
  rl_session_reset(&c->relay);
  if (relay_path) {
    input = relay_has_key && relay_new_nonce(c);
    if (input) rl_hex(c->relay.nonce[0], RL_NONCE_BYTES, nonce);
  }
  int n = ll_hello(h, sizeof h, &ident, input, nonce);
  if (n < 0 || cl_queue(c, h, (size_t)n)) return -1;
  return send_calibration(c);
}

/* ---------------------------------------------------------------- controller relay */
/* Reads the key file when its presence, change time or size differs from the last read. Returns 1 when the key
 * changed. */
static int relay_load(void) {
  struct stat st;
  struct relay_file now = {0, 0, 0, 0};
  if (relay_path && !stat(relay_path, &st)) {
    now.present = 1;
    now.sec = st.st_mtim.tv_sec;
    now.nsec = st.st_mtim.tv_nsec;
    now.size = st.st_size;
  }
  if (now.present == relay_seen.present && now.sec == relay_seen.sec && now.nsec == relay_seen.nsec &&
      now.size == relay_seen.size)
    return 0;
  relay_seen = now;
  unsigned char key[RL_KEY_BYTES];
  int has = now.present && rl_read_key(relay_path, key);
  int changed = has != relay_has_key || (has && memcmp(key, relay_key, sizeof key));
  relay_has_key = has;
  if (has) memcpy(relay_key, key, sizeof key);
  return changed;
}

/* A new nonce for every client of a headset with a relay key, as the line "N <nonce>". */
static void relay_nonces(void) {
  if (!relay_has_key) return;
  for (int i = 0; i < ncl; i++) {
    char line[2 * RL_NONCE_BYTES + 4] = "N ";
    if (!cl[i].relay.nonces || !relay_new_nonce(&cl[i])) continue;
    rl_hex(cl[i].relay.nonce[0], RL_NONCE_BYTES, line + 2);
    line[2 + 2 * RL_NONCE_BYTES] = '\n';
    if (cl_queue(&cl[i], line, 3 + 2 * RL_NONCE_BYTES)) {
      logi("client %d: more than %d bytes queued, disconnected", i, OUTCAP);
      cl_close(i--);
    }
  }
}

/* A relay line of a client (len bytes, no line feed): "K" is answered with "K 1" when its code matches, else with
 * "K 0"; after its "K" the client's other matching lines go to the headset's runtime. */
static void relay_line(struct client *c, char *ln, size_t len) {
  if (!relay_has_key) return;
  int r = rl_session_line(&c->relay, relay_key, ln, len);
  if (r == RL_REFUSED) {
    cl_queue(c, "K 0\n", 4);
    logi("relay: a client's relay hello does not match the relay key");
  } else if (r == RL_PROVEN) {
    if (relay_owner >= 0 && relay_owner != c->fd) hs_relay_end();
    relay_owner = c->fd;
    cl_queue(c, "K 1\n", 4);
    logi("relay: a PC with the relay key connected");
  } else if (r >= 0 && c->fd == relay_owner) {
    ln[r] = '\n';
    hs_relay_line(ln, (size_t)r + 1);
  }
}

/* ---------------------------------------------------------------- subnets and peers */
static int on_link(uint32_t a) {
  struct pr_net nets[PR_MAX_NETS];
  int n = pr_interfaces(nets, PR_MAX_NETS, 0);
  return pr_on_link(a, nets, n);
}

static char peer_list[PR_MAX_PEERS * 16 + 2] = "-";
static double peers_at = -10;

static const char *peers(void) {
  double now = mono();
  if (now - peers_at < PEERS_EVERY_S) return peer_list;
  peers_at = now;
  pr_peers(peer_list, sizeof peer_list, TCP_PORT, UDP_PORT);
  return peer_list;
}

/* ---------------------------------------------------------------- self-check */
/* Runs hs_self_check, called once more after a repair. Lines go to out: a repair or a note as "I", a fault as "E".
 * Returns 0 unless a fault remains. */
static int self_check(void (*out)(const char *fmt, ...)) {
  char msg[480];
  for (int i = 0; i < 2; i++) {
    msg[0] = 0;
    int r = hs_self_check(msg, sizeof msg);
    if (r > 0) {
      out("I %s", msg);
      continue;
    }
    if (r < 0) {
      out("E %s", msg);
      return -1;
    }
    if (msg[0]) out("I %s", msg);
    return 0;
  }
  return 0;
}

static void print_line(const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  vprintf(fmt, ap);
  va_end(ap);
  putchar('\n');
}

static int run_check(void) {
  printf("I lhsyncd %s\n", LHSYNC_PART_VERSION);
  int r = self_check(print_line);
  if (!r) printf("I ready\n");
  return r ? 1 : 0;
}

/* ---------------------------------------------------------------- the camera reader */
static pid_t child;
static int child_fd = -1;
static char cbuf[1 << 16];
static size_t clen;
static double kill_at, restart_at;
static int failures;

static void start_capture(void) {
  restart_at = mono() + RETRY_S; /* 0 once the reader runs */
  if (self_check(say)) return;
  int p[2];
  if (pipe(p)) {
    say("E capture_failed pipe: %s", strerror(errno));
    return;
  }
  char msg[480] = "";
  pid_t pid = hs_capture_start(p[1], msg, sizeof msg);
  if (pid < 0) snprintf(msg, sizeof msg, "capture_failed fork: %s", strerror(errno));
  close(p[1]);
  if (pid <= 0) {
    close(p[0]);
    say("E %s", msg);
    return;
  }
  restart_at = 0;
  child = pid;
  child_fd = p[0];
  fcntl(child_fd, F_SETFL, O_NONBLOCK);
  clen = 0;
  kill_at = 0;
  say("I lhsyncd: %s", msg);
}

static void stop_capture(void) {
  if (child <= 0) return;
  kill(child, SIGTERM);
  kill_at = mono() + KILL_AFTER_S;
}

/* Reader output to the clients, whole lines. A line that is not a reader record goes out as "E <name>: <text>". A "U"
 * line naming other cameras than the last one sends every client the calibration again, with the cameras read. */
static void pump(void) {
  for (;;) {
    ssize_t n = read(child_fd, cbuf + clen, sizeof cbuf - clen - 1);
    if (n <= 0) break;
    clen += n;
    size_t s = 0;
    for (size_t i = 0; i < clen; i++) {
      if (cbuf[i] != '\n') continue;
      char *ln = cbuf + s;
      size_t len = i - s + 1;
      char use[sizeof cameras_read];
      if (ll_parse_use(ln, len, use, sizeof use)) {
        if (strcmp(use, cameras_read)) {
          memcpy(cameras_read, use, sizeof cameras_read);
          logi("cameras read: %s, calibration sent again", use);
          for (int c = 0; c < ncl; c++)
            if (send_calibration(&cl[c])) {
              logi("client %d: more than %d bytes queued, disconnected", c, OUTCAP);
              cl_close(c--);
            }
        }
      } else if (ll_is_record(ln, len)) {
        if (ln[0] == 'F') failures = 0;
        broadcast(ln, len);
      } else if (len > 1) {
        char m[300];
        int k = ll_stray(m, sizeof m, hs_capture_name, ln, len - 1);
        if (k > 0) {
          m[k - 1] = 0;
          logi("%s", m + 2);
          m[k - 1] = '\n';
          broadcast(m, (size_t)k);
        }
      }
      s = i + 1;
    }
    memmove(cbuf, cbuf + s, clen - s);
    clen -= s;
    if (clen >= sizeof cbuf - 1) clen = 0; /* a line longer than the buffer is dropped */
  }
}

static void reap(void) {
  if (child <= 0) return;
  int st;
  pid_t r = waitpid(child, &st, WNOHANG);
  if (r == child) {
    if (child_fd >= 0) {
      pump(); /* what it wrote between the last read and its exit */
      close(child_fd);
      child_fd = -1;
    }
    child = 0;
    kill_at = 0;
    if (ncl) {
      failures++;
      double wait = failures < 3 ? 2 : failures < 6 ? 10 : 30;
      say("W lhsight exited (status %d), restarting in %.0f s", st, wait);
      restart_at = mono() + wait;
    } else {
      logi("lhsight stopped");
    }
  } else if (kill_at && mono() > kill_at) {
    kill(child, SIGKILL);
    kill_at = 0;
  }
}

/* ---------------------------------------------------------------- the updater */
/* "R update" runs `sh <hs_updater()> --detach`; its lines go to the clients as "I update: <line>", a failure as
 * "W update failed: <last line>". */
static pid_t updater;
static int updater_fd = -1;
static char ubuf[512], ulast[300];
static size_t ulen;

static void start_update(void) {
  const char *script = hs_updater();
  if (!script) {
    say("W update failed: this headset part cannot update itself");
    return;
  }
  if (updater > 0) {
    say("I update: already running");
    return;
  }
  int p[2];
  if (pipe(p)) {
    say("W update failed: pipe: %s", strerror(errno));
    return;
  }
  pid_t pid = fork();
  if (pid == 0) {
    int nul = open("/dev/null", O_RDONLY);
    if (nul >= 0) dup2(nul, 0);
    dup2(p[1], 1);
    dup2(p[1], 2);
    for (int fd = 3; fd < 1024; fd++) close(fd);
    signal(SIGPIPE, SIG_DFL);
    execl("/bin/sh", "sh", script, "--detach", (char *)NULL);
    _exit(127);
  }
  close(p[1]);
  if (pid < 0) {
    close(p[0]);
    say("W update failed: fork: %s", strerror(errno));
    return;
  }
  updater = pid;
  updater_fd = p[0];
  fcntl(updater_fd, F_SETFL, O_NONBLOCK);
  ulen = 0;
  ulast[0] = 0;
  logi("update: sh %s --detach started", script);
}

static void update_line(const char *ln, size_t len) {
  while (len && (ln[len - 1] == '\r' || ln[len - 1] == ' ')) len--;
  if (!len) return;
  snprintf(ulast, sizeof ulast, "%.*s", (int)len, ln);
  say("I update: %s", ulast);
}

/* The updater's output to the clients, whole lines; at its end the rest, and the pipe is closed. */
static void pump_update(void) {
  for (;;) {
    ssize_t n = read(updater_fd, ubuf + ulen, sizeof ubuf - ulen);
    if (n < 0 && (errno == EAGAIN || errno == EINTR)) return;
    if (n <= 0) {
      update_line(ubuf, ulen);
      close(updater_fd);
      updater_fd = -1;
      return;
    }
    ulen += n;
    size_t s = 0;
    for (size_t i = 0; i < ulen; i++)
      if (ubuf[i] == '\n') {
        update_line(ubuf + s, i - s);
        s = i + 1;
      }
    if (s == 0 && ulen == sizeof ubuf) s = ulen, update_line(ubuf, ulen); /* a line longer than the buffer */
    memmove(ubuf, ubuf + s, ulen - s);
    ulen -= s;
  }
}

/* The updater's exit, after its output. */
static void reap_update(void) {
  if (updater <= 0 || updater_fd >= 0) return;
  int st;
  if (waitpid(updater, &st, WNOHANG) != updater) return;
  updater = 0;
  if (WIFEXITED(st) && !WEXITSTATUS(st)) return;
  if (ulast[0])
    say("W update failed: %s", ulast);
  else
    say("W update failed: exit status %d", WIFEXITED(st) ? WEXITSTATUS(st) : 128 + WTERMSIG(st));
}

/* ---------------------------------------------------------------- main */
static volatile sig_atomic_t quit;
static void on_term(int s) {
  (void)s;
  quit = 1;
}

static int listen_tcp(void) {
  int s = socket(AF_INET, SOCK_STREAM, 0), on = 1;
  setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &on, sizeof on);
  struct sockaddr_in a = {0};
  a.sin_family = AF_INET;
  a.sin_port = htons(TCP_PORT);
  a.sin_addr.s_addr = htonl(INADDR_ANY);
  if (bind(s, (struct sockaddr *)&a, sizeof a) || listen(s, 4)) {
    close(s);
    return -1;
  }
  fcntl(s, F_SETFL, O_NONBLOCK);
  return s;
}

static int listen_udp(void) {
  int s = socket(AF_INET, SOCK_DGRAM, 0), on = 1;
  setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &on, sizeof on);
  struct sockaddr_in a = {0};
  a.sin_family = AF_INET;
  a.sin_port = htons(UDP_PORT);
  a.sin_addr.s_addr = htonl(INADDR_ANY);
  if (bind(s, (struct sockaddr *)&a, sizeof a)) {
    close(s);
    return -1;
  }
  fcntl(s, F_SETFL, O_NONBLOCK);
  return s;
}

static void answer_discovery(int us) {
  char b[64];
  struct sockaddr_in from;
  socklen_t fl = sizeof from;
  ssize_t n = recvfrom(us, b, sizeof b - 1, 0, (struct sockaddr *)&from, &fl);
  if (n <= 0 || !ll_is_discovery_query(b, (size_t)n)) return;
  if (from.sin_family != AF_INET || !on_link(from.sin_addr.s_addr)) return;
  char r[512];
  int k = ll_discovery_reply(r, sizeof r, &ident, TCP_PORT, child > 0, peers());
  if (k > 0) sendto(us, r, (size_t)k, 0, (struct sockaddr *)&from, fl);
}

static void accept_client(int ts, double now) {
  struct sockaddr_in from;
  socklen_t fl = sizeof from;
  int fd = accept(ts, (struct sockaddr *)&from, &fl);
  if (fd < 0) return;
  if (from.sin_family != AF_INET || !on_link(from.sin_addr.s_addr)) {
    char ip[INET_ADDRSTRLEN] = "?";
    inet_ntop(AF_INET, &from.sin_addr, ip, sizeof ip);
    logi("client %s refused: not on the subnet of an interface", ip);
    close(fd);
    return;
  }
  if (ncl == MAXC) {
    close(fd);
    return;
  }
  int on = 1, idle = 5, intvl = 2, cnt = 3;
  setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &on, sizeof on);
  setsockopt(fd, SOL_SOCKET, SO_KEEPALIVE, &on, sizeof on);
  setsockopt(fd, IPPROTO_TCP, TCP_KEEPIDLE, &idle, sizeof idle);
  setsockopt(fd, IPPROTO_TCP, TCP_KEEPINTVL, &intvl, sizeof intvl);
  setsockopt(fd, IPPROTO_TCP, TCP_KEEPCNT, &cnt, sizeof cnt);
  struct client *c = &cl[ncl++];
  memset(c, 0, sizeof *c);
  c->fd = fd;
  c->out = malloc(OUTCAP);
  c->last_rx = now;
  if (!c->out || send_hello(c)) {
    cl_close(ncl - 1);
    return;
  }
  logi("client connected (%d)", ncl);
  if (child > 0 && kill_at) logi("client connected while lhsight stops: lhsight starts again after it exits");
  if (child <= 0) {
    failures = 0;
    restart_at = now;
  }
}

/* Client input: clock round trips, update requests, relay lines. */
static void read_client(int i, double now) {
  struct client *c = &cl[i];
  int fd = c->fd;
  ssize_t n = recv(c->fd, c->in + c->ilen, sizeof c->in - c->ilen - 1, MSG_DONTWAIT);
  if (n <= 0) {
    cl_close(i);
    return;
  }
  long long t = mono_ns();
  c->ilen += n;
  c->last_rx = now;
  size_t s = 0;
  for (size_t j = 0; j < c->ilen; j++) {
    if (c->in[j] != '\n') continue;
    c->in[j] = 0;
    unsigned seq;
    long long pc;
    if (ll_parse_ping(c->in + s, &seq, &pc)) {
      char r[96];
      int k = ll_pong(r, sizeof r, seq, pc, t);
      if (k > 0) cl_queue(c, r, (size_t)k);
    } else if (ll_is_update_request(c->in + s)) {
      start_update();
      if (i >= ncl || cl[i].fd != fd) return; /* a line to the clients closed this one */
    } else if (relay_path && rl_is_relay_line(c->in + s)) {
      relay_line(c, c->in + s, j - s);
    }
    s = j + 1;
  }
  memmove(c->in, c->in + s, c->ilen - s);
  c->ilen -= s;
  if (c->ilen >= sizeof c->in - 1) c->ilen = 0;
}

int main(int argc, char **argv) {
  if (argc > 1 && !strcmp(argv[1], "--check")) return run_check();
  signal(SIGPIPE, SIG_IGN);
  signal(SIGTERM, on_term);
  signal(SIGINT, on_term);
  device_info();
  int ts = listen_tcp(), us = listen_udp();
  if (ts < 0 || us < 0) {
    logi("ports %d/%d in use", TCP_PORT, UDP_PORT);
    return 3;
  }
  hs_init(argc, argv);
  logi("lhsyncd %s: serial %s, TCP %d, discovery UDP %d", LHSYNC_PART_VERSION, serial, TCP_PORT, UDP_PORT);
  self_check(say);
  relay_path = hs_relay_key();
  relay_load();
  double idle_since = 0, relay_key_at = mono(), relay_nonce_at = relay_key_at;
  while (!quit) {
    struct pollfd pf[4 + MAXC];
    int np = 0;
    pf[np++] = (struct pollfd){ts, POLLIN, 0};
    pf[np++] = (struct pollfd){us, POLLIN, 0};
    int cpi = -1, upi = -1;
    if (child_fd >= 0) {
      cpi = np;
      pf[np++] = (struct pollfd){child_fd, POLLIN, 0};
    }
    if (updater_fd >= 0) {
      upi = np;
      pf[np++] = (struct pollfd){updater_fd, POLLIN, 0};
    }
    int c0 = np;
    for (int i = 0; i < ncl; i++) pf[np++] = (struct pollfd){cl[i].fd, POLLIN | (cl[i].olen ? POLLOUT : 0), 0};
    poll(pf, np, 100);
    double now = mono();

    if (pf[1].revents & POLLIN) answer_discovery(us);
    if (pf[0].revents & POLLIN) accept_client(ts, now);
    for (int i = ncl - 1; i >= 0; i--) {
      if (c0 + i >= np) continue; /* accepted in this round: no poll entry */
      short re = pf[c0 + i].revents;
      if (re & (POLLERR | POLLHUP | POLLNVAL)) {
        cl_close(i);
        continue;
      }
      if (re & POLLIN) read_client(i, now);
    }
    for (int i = ncl - 1; i >= 0; i--)
      if (now - cl[i].last_rx > SILENT_S) {
        logi("client silent for %d s, disconnected", SILENT_S);
        cl_close(i);
      }
    if (cpi >= 0 && (pf[cpi].revents & (POLLIN | POLLHUP))) pump();
    reap();
    if (upi >= 0 && updater_fd >= 0 && (pf[upi].revents & (POLLIN | POLLHUP))) pump_update();
    reap_update();
    if (relay_path && now - relay_key_at >= RELAY_KEY_EVERY_S) {
      relay_key_at = now;
      if (relay_load()) {
        logi("relay key %s: the clients are disconnected", relay_has_key ? "read" : "gone");
        while (ncl) cl_close(0);
      }
    }
    if (relay_path && now - relay_nonce_at >= RELAY_NONCE_EVERY_S) {
      relay_nonce_at = now;
      relay_nonces();
    }
    for (int i = 0; i < ncl; i++) cl_flush(i);

    if (ncl) {
      idle_since = 0;
      if (child <= 0 && restart_at && now >= restart_at) start_capture();
    } else {
      if (!idle_since) idle_since = now;
      restart_at = 0;
      if (child > 0 && !kill_at && now - idle_since > IDLE_STOP_S) {
        logi("no clients: stopping lhsight");
        stop_capture();
      }
    }
  }
  if (child > 0) {
    kill(child, SIGTERM);
    int i = 0;
    while (i < 30 && waitpid(child, NULL, WNOHANG) == 0) i++, usleep(100000);
    if (i == 30) kill(child, SIGKILL), waitpid(child, NULL, 0);
  }
  logi("lhsyncd exiting");
  return 0;
}
