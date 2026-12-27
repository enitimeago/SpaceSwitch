/* Steam Frame backend of lhsyncd (headsets/common/headset.h). */
#define _GNU_SOURCE
#include <dirent.h>
#include <fcntl.h>
#include <limits.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "headset.h"
#include "lhsight.h"

#define XRSERVICE_JSON "/persist/xrservice.json"   /* cameras: intrinsics, extrinsics to camera 0 */
#define DEVICE_JSON "/persist/device_config.json"  /* place of the head (SteamVR's HMD pose) against the cameras */
#define VRPATHREG "/opt/steamvr/bin/linuxarm64/vrpathreg"
#define DRIVER_NAME "lhsync_frame"
#define DRIVER_SO "bin/linuxarm64/driver_lhsync_frame.so"

const char *const hs_capture_name = "lhsight";

void hs_log(const char *line) { fprintf(stderr, "%s\n", line); /* stderr goes to the journal */ }

void hs_init(int argc, char **argv) { (void)argc, (void)argv; }

static char *slurp(const char *path, size_t *len) {
  FILE *f = fopen(path, "rb");
  if (!f) return NULL;
  size_t cap = 1 << 16, n = 0;
  char *b = malloc(cap);
  for (size_t r; b && (r = fread(b + n, 1, cap - n, f)) > 0;) {
    n += r;
    if (n == cap) {
      char *nb = realloc(b, cap *= 2);
      if (!nb) free(b);
      b = nb;
    }
  }
  fclose(f);
  if (b) b[n] = 0, *len = n; /* n < cap: room for the terminator */
  return b;
}

/* The string value of "key" at the first place it appears in json. */
static void json_str(const char *json, const char *key, char *out, size_t n) {
  char k[64];
  snprintf(k, sizeof k, "\"%s\"", key);
  const char *s = json ? strstr(json, k) : NULL;
  out[0] = 0;
  if (!s || !(s = strchr(s + strlen(k), ':')) || !(s = strchr(s, '"'))) return;
  const char *e = strchr(++s, '"');
  if (e) snprintf(out, n, "%.*s", (int)(e - s), s);
}

void hs_device_info(char *serial, char *model, char *fw, size_t n) {
  size_t len;
  char *dc = slurp(DEVICE_JSON, &len);
  json_str(dc, "device_serial_number", serial, n);
  free(dc);
  snprintf(model, n, "Steam Frame");
  fw[0] = 0;
  FILE *f = fopen("/etc/os-release", "r");
  char line[256];
  while (f && fgets(line, sizeof line, f))
    if (!strncmp(line, "BUILD_ID=", 9)) {
      line[strcspn(line, "\r\n")] = 0;
      snprintf(fw, n, "SteamOS_%s", line + 9);
    }
  if (f) fclose(f);
}

/* Both factory files in one JSON object: {"kind": "steam_frame", "xrservice": {...}, "device_config": {...}}, with
 * "use": [<use>] when the reader named the cameras it reads. */
int hs_calibration(char **data, size_t *len, char *name, size_t n, const char *use) {
  size_t la = 0, lb = 0;
  char *a = slurp(XRSERVICE_JSON, &la), *b = slurp(DEVICE_JSON, &lb);
  if (!a || !b || !la || !lb) {
    free(a), free(b);
    snprintf(name, n, "no camera calibration (%s, %s)", XRSERVICE_JSON, DEVICE_JSON);
    return -1;
  }
  static const char h[] = "{\"kind\": \"steam_frame\", \"xrservice\": ", m[] = ", \"device_config\": ", t[] = "}\n";
  char u[96] = "";
  if (use && use[0]) snprintf(u, sizeof u, ", \"use\": [%s]", use);
  *len = strlen(h) + la + strlen(m) + lb + strlen(u) + strlen(t);
  char *o = *data = malloc(*len);
  if (!o) {
    free(a), free(b);
    snprintf(name, n, "out of memory");
    return -1;
  }
  memcpy(o, h, strlen(h)), o += strlen(h);
  memcpy(o, a, la), o += la;
  memcpy(o, m, strlen(m)), o += strlen(m);
  memcpy(o, b, lb), o += lb;
  memcpy(o, u, strlen(u)), o += strlen(u);
  memcpy(o, t, strlen(t));
  free(a), free(b);
  snprintf(name, n, "factory/xrservice.json");
  return 0;
}

/* Cameras that see the base stations: the entries of "cameras" in xrservice.json whose "sourceCamera" is "upper_<side>"
 * (upper_left, upper_right), by their place. backup[k]: the "slam_<side>" camera of the same side, -1 for none. */
static unsigned upper_cameras(int backup[4]) {
  size_t len;
  char *xr = slurp(XRSERVICE_JSON, &len), src[4][32] = {""};
  const char *s = xr, *q;
  for (int k = 0; s && k < 4 && (s = strstr(s, "\"sourceCamera\"")); k++) {
    s += strlen("\"sourceCamera\"");
    if (!(q = strchr(s, ':')) || !(q = strchr(q, '"'))) break;
    const char *e = strchr(q + 1, '"');
    if (e) snprintf(src[k], sizeof src[k], "%.*s", (int)(e - q - 1), q + 1);
  }
  free(xr);
  unsigned mask = 0;
  for (int k = 0; k < 4; k++) {
    backup[k] = -1;
    if (strncmp(src[k], "upper_", 6)) continue;
    mask |= 1u << k;
    for (int j = 0; j < 4; j++)
      if (!strncmp(src[j], "slam_", 5) && !strcmp(src[j] + 5, src[k] + 6)) backup[k] = j;
  }
  return mask;
}

pid_t hs_capture_start(int out_fd, char *msg, size_t n) {
  pid_t parent = getpid(), pid = fork();
  if (pid == 0) {
    prctl(PR_SET_PDEATHSIG, SIGTERM); /* the reader ends with lhsyncd; it holds XRService's buffers */
    if (getppid() != parent) _exit(1);
    signal(SIGTERM, SIG_DFL);
    signal(SIGINT, SIG_DFL);
    signal(SIGPIPE, SIG_DFL);
    dup2(out_fd, 1);
    dup2(out_fd, 2);
    for (int fd = 3; fd < 1024; fd++) close(fd);
    int backup[4];
    unsigned cameras = upper_cameras(backup);
    _exit(lhsight_main(cameras, backup));
  }
  if (pid < 0) return -1;
  snprintf(msg, n, "lhsight started");
  return pid;
}

/* ---------------------------------------------------------------- self-check */

/* The directory of this executable, resolved (PATH_MAX bytes). Returns 0 on success. */
static int exe_dir(char *out) {
  ssize_t k = readlink("/proc/self/exe", out, PATH_MAX - 1);
  if (k <= 0) return -1;
  out[k] = 0;
  char *slash = strrchr(out, '/');
  if (!slash) return -1;
  *slash = 0;
  return 0;
}

/* <directory of this executable>/lhsync_frame, resolved. Returns 0 on success. */
static int driver_dir(char *out, size_t n) {
  char dir[PATH_MAX];
  if (exe_dir(dir)) return -1;
  return snprintf(out, n, "%s/" DRIVER_NAME, dir) < (int)n ? 0 : -1;
}

/* update.sh next to lhsyncd (install.sh puts it there). */
const char *hs_updater(void) {
  static char path[PATH_MAX + 16];
  char dir[PATH_MAX];
  if (exe_dir(dir) || snprintf(path, sizeof path, "%s/update.sh", dir) >= (int)sizeof path) return NULL;
  return access(path, R_OK) ? NULL : path;
}

/* relay.key next to lhsyncd (install.sh --relay-key-file puts it there). */
const char *hs_relay_key(void) {
  static char path[PATH_MAX + 16];
  char dir[PATH_MAX];
  if (exe_dir(dir) || snprintf(path, sizeof path, "%s/relay.key", dir) >= (int)sizeof path) return NULL;
  return path;
}

/* 1 when a process runs whose command (file name of the first word of /proc/<pid>/cmdline) is name. */
static int process_running(const char *name) {
  DIR *d = opendir("/proc");
  if (!d) return 0;
  struct dirent *e;
  int found = 0;
  while (!found && (e = readdir(d))) {
    if (e->d_name[0] < '1' || e->d_name[0] > '9') continue;
    char p[300], cmd[512];
    snprintf(p, sizeof p, "/proc/%s/cmdline", e->d_name);
    int fd = open(p, O_RDONLY);
    if (fd < 0) continue;
    ssize_t n = read(fd, cmd, sizeof cmd - 1);
    close(fd);
    if (n <= 0) continue;
    cmd[n] = 0;
    const char *base = strrchr(cmd, '/') ? strrchr(cmd, '/') + 1 : cmd;
    found = !strcmp(base, name);
  }
  closedir(d);
  return found;
}

/* $HOME/.config/openvr/openvrpaths.vrpath, NUL-terminated (malloc'd), or NULL. */
static char *openvr_paths(void) {
  const char *home = getenv("HOME");
  if (!home) return NULL;
  char p[PATH_MAX];
  size_t len;
  snprintf(p, sizeof p, "%s/.config/openvr/openvrpaths.vrpath", home);
  return slurp(p, &len);
}

/* Copies the JSON string that starts at s (at its opening quote) to out, unescaped. Returns the character after it. */
static const char *json_string_at(const char *s, char *out, size_t n) {
  size_t o = 0;
  for (s++; *s && *s != '"'; s++) {
    char c = *s;
    if (c == '\\' && s[1]) c = *++s;
    if (o + 1 < n) out[o++] = c;
  }
  out[o] = 0;
  return *s ? s + 1 : s;
}

/* The strings of the array "key" in json, one after another, through cb; stops when cb returns nonzero. */
static int json_array_strings(const char *json, const char *key, int (*cb)(const char *, void *), void *arg) {
  char k[64];
  snprintf(k, sizeof k, "\"%s\"", key);
  const char *s = json ? strstr(json, k) : NULL;
  if (!s || !(s = strchr(s + strlen(k), '['))) return 0;
  for (s++; *s && *s != ']';) {
    if (*s == '"') {
      char v[PATH_MAX];
      s = json_string_at(s, v, sizeof v);
      if (cb(v, arg)) return 1;
    } else {
      s++;
    }
  }
  return 0;
}

static int same_dir(const char *listed, void *arg) {
  const char *dir = arg;
  if (!strcmp(listed, dir)) return 1;
  char a[PATH_MAX], b[PATH_MAX];
  return realpath(listed, a) && realpath(dir, b) && !strcmp(a, b);
}

static int first_string(const char *v, void *arg) {
  snprintf(arg, PATH_MAX, "%s", v);
  return 1;
}

/* 1 when SteamVR's settings disable the driver: section "driver_lhsync_frame" holds "enable": false or
 * "blocked_by_safe_mode": true. */
static int driver_blocked(const char *paths) {
  char config[PATH_MAX] = "", file[PATH_MAX + 32];
  if (!json_array_strings(paths, "config", first_string, config) || !config[0]) return 0;
  snprintf(file, sizeof file, "%s/steamvr.vrsettings", config);
  size_t len;
  char *s = slurp(file, &len);
  if (!s) return 0;
  int blocked = 0;
  const char *sec = strstr(s, "\"driver_" DRIVER_NAME "\"");
  const char *beg = sec ? strchr(sec, '{') : NULL;
  const char *end = beg ? strchr(beg, '}') : NULL;
  if (beg && end) {
    static const char *const keys[2] = {"\"enable\"", "\"blocked_by_safe_mode\""};
    static const char *const vals[2] = {"false", "true"};
    for (int i = 0; i < 2 && !blocked; i++) {
      const char *k = strstr(beg, keys[i]);
      if (!k || k > end) continue;
      const char *v = strchr(k + strlen(keys[i]), ':');
      if (!v || v > end) continue;
      for (v++; *v == ' ' || *v == '\t' || *v == '\r' || *v == '\n'; v++) {
      }
      blocked = !strncmp(v, vals[i], strlen(vals[i]));
    }
  }
  free(s);
  return blocked;
}

/* Runs `vrpathreg adddriver dir`. Returns its exit status, -1 when it did not run. */
static int register_driver(const char *dir) {
  pid_t pid = fork();
  if (pid == 0) {
    int nul = open("/dev/null", O_RDWR);
    if (nul >= 0) dup2(nul, 0), dup2(nul, 1), dup2(nul, 2);
    execl(VRPATHREG, "vrpathreg", "adddriver", dir, (char *)NULL);
    _exit(127);
  }
  if (pid < 0) return -1;
  int st = 0;
  if (waitpid(pid, &st, 0) != pid) return -1;
  return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}

/* The driver's socket; it is made when SteamVR loads the driver. *st: its state. */
static int socket_present(char *path, size_t n, struct stat *st) {
  const char *rt = getenv("XDG_RUNTIME_DIR");
  char fallback[64];
  if (!rt || !rt[0]) {
    snprintf(fallback, sizeof fallback, "/run/user/%u", (unsigned)getuid());
    rt = fallback;
  }
  snprintf(path, n, "%s/lhsync/xrfds.sock", rt);
  return !stat(path, st) && S_ISSOCK(st->st_mode);
}

static int newer(const struct timespec *a, const struct timespec *b) {
  return a->tv_sec != b->tv_sec ? a->tv_sec > b->tv_sec : a->tv_nsec > b->tv_nsec;
}

int hs_self_check(char *msg, size_t n) {
  char dir[PATH_MAX], p[PATH_MAX + 64], so[PATH_MAX + 64];
  msg[0] = 0;
  if (driver_dir(dir, sizeof dir)) {
    snprintf(msg, n, "driver_missing the folder of lhsyncd is unknown");
    return -1;
  }
  snprintf(p, sizeof p, "%s/driver.vrdrivermanifest", dir);
  int have_manifest = !access(p, R_OK);
  snprintf(so, sizeof so, "%s/%s", dir, DRIVER_SO);
  if (!have_manifest || access(so, R_OK)) {
    snprintf(msg, n, "driver_missing %s is incomplete", dir);
    return -1;
  }
  static int just_registered; /* the previous call registered the driver */
  char *paths = openvr_paths();
  int registered = paths && json_array_strings(paths, "external_drivers", same_dir, dir);
  if (!registered) {
    free(paths);
    if (just_registered) {
      just_registered = 0;
      snprintf(msg, n, "driver_unregistered openvrpaths.vrpath does not list %s after vrpathreg adddriver", dir);
      return -1;
    }
    int r = register_driver(dir);
    if (r == 0) {
      just_registered = 1;
      snprintf(msg, n, "frame driver registered again");
      return 1;
    }
    snprintf(msg, n, "driver_unregistered vrpathreg adddriver %s failed (status %d)", dir, r);
    return -1;
  }
  just_registered = 0;
  int blocked = driver_blocked(paths);
  free(paths);
  if (blocked) {
    snprintf(msg, n, "driver_blocked SteamVR's settings disable the %s driver", DRIVER_NAME);
    return -1;
  }
  if (!process_running("vrserver")) {
    snprintf(msg, n, "steamvr_down SteamVR (vrserver) is not running on the headset");
    return -1;
  }
  struct stat sock, lib;
  if (!socket_present(p, sizeof p, &sock)) {
    snprintf(msg, n, "socket_missing %s is absent: SteamVR on the headset has not loaded the %s driver", p,
             DRIVER_NAME);
    return -1;
  }
  if (!process_running("XRService")) {
    snprintf(msg, n, "xrservice_down XRService (the headset's tracking) is not running");
    return -1;
  }
  /* A driver file newer than the socket: SteamVR on the headset runs the previous driver. */
  static int stale_said;
  if (!stat(so, &lib) && newer(&lib.st_mtim, &sock.st_mtim)) {
    stale_said = 1;
    snprintf(msg, n, "update: LHSync %s installed; restart SteamVR on the headset to load it", LHSYNC_PART_VERSION);
  } else if (stale_said) {
    stale_said = 0;
    snprintf(msg, n, "update: SteamVR on the headset loaded LHSync %s", LHSYNC_PART_VERSION);
  }
  return 0;
}

/* ---------------------------------------------------------------- controller relay */
#define RELAY_RETRY_S 1.0 /* s until the driver's socket is tried again */

static int relay_fd = -1; /* connection to the lhsync_frame driver for relay lines; -1 none */
static double relay_retry_at;

static double mono_s(void) {
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return t.tv_sec + t.tv_nsec / 1e9;
}

/* Connects to the driver's socket and sends the request "R". Returns the fd, or -1. */
static int relay_connect(void) {
  struct sockaddr_un a;
  struct stat st;
  char path[sizeof a.sun_path];
  if (!socket_present(path, sizeof path, &st)) return -1;
  int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
  if (fd < 0) return -1;
  memset(&a, 0, sizeof a);
  a.sun_family = AF_UNIX;
  memcpy(a.sun_path, path, sizeof a.sun_path);
  if (connect(fd, (struct sockaddr *)&a, sizeof a) || send(fd, "R\n", 2, MSG_NOSIGNAL) != 2) {
    close(fd);
    return -1;
  }
  return fd;
}

/* The line goes to the lhsync_frame driver; a line the socket does not take whole ends the connection. */
void hs_relay_line(const char *line, size_t len) {
  if (relay_fd < 0) {
    double now = mono_s();
    if (now < relay_retry_at) return;
    relay_retry_at = now + RELAY_RETRY_S;
    relay_fd = relay_connect();
    if (relay_fd < 0) return;
  }
  if (send(relay_fd, line, len, MSG_DONTWAIT | MSG_NOSIGNAL) != (ssize_t)len) hs_relay_end();
}

void hs_relay_end(void) {
  if (relay_fd >= 0) close(relay_fd);
  relay_fd = -1;
}
