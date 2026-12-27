// lhsight (Steam Frame): bright-spot reader of the four tracking cameras, run by lhsyncd in a child process.
#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/dma-buf.h>
#include <linux/videodev2.h>
#include <poll.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/syscall.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

#include "blobs.h"
#include "csid_vc.h"
#include "lhsight.h"

#define NCAM 4    // XRService's tracking cameras; its indices are the calibration's cameras
#define NBUF 16   // buffers per camera ring read with VIDIOC_QUERYBUF
#define THR 64    // lowest threshold of the dim pass
#define QUIET 0.006     // s: a camera's next frame comes 8.4 ms after a long frame, 21.6 ms after a short one
#define STALLED 0.25    // s without a frame: the cameras are paused (headset off); polled every 20 ms

typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;

#define NPITCH 8           // candidate row pitches per camera
#define PITCH_VOTES 3      // consecutive frames that pick the same pitch settle it
#define PITCH_PATIENCE 300 // frames without a settled pitch before a warning (about 5 s)

struct cam {
  char dev[64];
  int vfd, w, h, nb;
  int stride;                 // row pitch of the luma, 0 until settled (pick_pitch)
  int bpl;                    // V4L2's bytesperline
  int pitch[NPITCH], npitch;  // candidate pitches
  int vote, votes;            // the pitch the last clear frames picked, consecutive picks
  u32 tries;                  // frames looked at for the pitch
  int xfd[NBUF];  // XRService's fd numbers
  int fd[NBUF];   // the same buffers in this process
  u8 *map[NBUF];
  size_t len[NBUF];
  unsigned seq[NBUF];
  u32 k;          // frames seen
  int m1, m2;     // the previous two means
  double last, prev, prev2;  // times the last three frames were found (CLOCK_MONOTONIC s)
  double polled;             // time of the last poll
  u32 top;                   // highest frame sequence found in the stream: a lower one starts a new stream
  unsigned watch;            // RDIs of the CSID behind the camera whose filters are watched (cv_watch)
  u32 wval[CV_NRDI];         // their CFG0 values
  int rdi;                   // RDI that feeds the node (cv_node_rdi), -1 unknown
};
static struct cam C[NCAM];
static struct bl_bufs bb;
static u32 nscan, ntorn, npoll;
static u64 scan_ns;
static double lag_sum;
static u32 lag_n;
static clockid_t ts_clock = -1;  // clock of the V4L2 timestamps
static unsigned reading;         // cameras read
static unsigned given;           // cameras to read, as lhsight_main was given them
static int backup[NCAM];         // camera read instead of a camera that may deliver another's image, -1 for none
static int decided;              // the cameras read are decided ("U" sent): frames go out
static int vc_off;               // backups read: the CSID's VC filters could not be read or set apart; no more checks

static void out(const char *fmt, ...) {
  char b[2600];
  va_list ap;
  va_start(ap, fmt);
  int n = vsnprintf(b, sizeof b - 1, fmt, ap);
  va_end(ap);
  if (n < 0) return;
  if (n > (int)sizeof b - 2) n = sizeof b - 2;
  b[n++] = '\n';
  for (int o = 0; o < n;) {
    ssize_t w = write(1, b + o, n - o);
    if (w <= 0) {
      if (errno == EINTR) continue;
      _exit(1);  // lhsyncd closed the pipe
    }
    o += w;
  }
}

static double now_s(clockid_t c) {
  struct timespec t;
  clock_gettime(c, &t);
  return t.tv_sec + t.tv_nsec / 1e9;
}

static u64 now_ns(void) {
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return (u64)t.tv_sec * 1000000000ull + t.tv_nsec;
}

// ---------------------------------------------------------------- XRService's cameras
static pid_t xrservice_pid(void) {
  DIR *d = opendir("/proc");
  if (!d) return 0;
  struct dirent *e;
  pid_t found = 0;
  while (!found && (e = readdir(d))) {
    if (e->d_name[0] < '0' || e->d_name[0] > '9') continue;
    char p[300], cmd[512];
    snprintf(p, sizeof p, "/proc/%s/cmdline", e->d_name);
    int fd = open(p, O_RDONLY);
    if (fd < 0) continue;
    ssize_t n = read(fd, cmd, sizeof cmd - 1);
    close(fd);
    if (n <= 0) continue;
    cmd[n] = 0;
    const char *base = strrchr(cmd, '/') ? strrchr(cmd, '/') + 1 : cmd;
    if (!strcmp(base, "XRService")) found = atoi(e->d_name);
  }
  closedir(d);
  return found;
}

// The video node of each camera index, from XRService's log (the last start's lines):
// "TrackingCameraInit: index: <index>. video device: <node>".
static int camera_nodes(pid_t xr) {
  char dir[64], log[512] = "";
  snprintf(dir, sizeof dir, "/proc/%d/fd", xr);
  DIR *d = opendir(dir);
  if (!d) return 0;
  struct dirent *e;
  while ((e = readdir(d))) {
    char p[400], l[512];
    snprintf(p, sizeof p, "%s/%s", dir, e->d_name);
    ssize_t n = readlink(p, l, sizeof l - 1);
    if (n <= 0) continue;
    l[n] = 0;
    if (strstr(l, "/XRService-") && n > 4 && !strcmp(l + n - 4, ".log")) {
      snprintf(log, sizeof log, "%s", l);
      break;
    }
  }
  closedir(d);
  FILE *f = log[0] ? fopen(log, "r") : NULL;
  if (!f) return 0;
  char line[1024];
  int found = 0;
  while (fgets(line, sizeof line, f)) {
    const char *s = strstr(line, "TrackingCameraInit: index: ");
    int i;
    char dev[64];
    if (!s || sscanf(s, "TrackingCameraInit: index: %d. video device: %63[^. \n]", &i, dev) != 2 || i < 0 || i >= NCAM) continue;
    if (!C[i].dev[0]) found++;
    snprintf(C[i].dev, sizeof C[i].dev, "%s", dev);
  }
  fclose(f);
  return found;
}

// The CSID RDI that feeds a video node ("/dev/video9"), -1 unknown.
static int node_rdi(const char *dev) {
  const char *base = strrchr(dev, '/') ? strrchr(dev, '/') + 1 : dev;
  char path[128], name[64] = "";
  if (snprintf(path, sizeof path, "/sys/class/video4linux/%s/name", base) >= (int)sizeof path) return -1;
  int fd = open(path, O_RDONLY | O_CLOEXEC);
  if (fd < 0) return -1;
  ssize_t n = read(fd, name, sizeof name - 1);
  close(fd);
  name[n > 0 ? n : 0] = 0;
  return cv_node_rdi(name);
}

static int querybuf(struct cam *c, int i, struct v4l2_buffer *b, struct v4l2_plane *pl) {
  memset(b, 0, sizeof *b);
  memset(pl, 0, VIDEO_MAX_PLANES * sizeof *pl);
  b->type = V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE;
  b->index = i;
  b->m.planes = pl;
  b->length = VIDEO_MAX_PLANES;
  return ioctl(c->vfd, VIDIOC_QUERYBUF, b);
}

static void add_pitch(struct cam *c, size_t s, size_t len) {
  if (s < (size_t)c->w || s * (c->h - 1) + c->w > len || c->npitch == NPITCH) return;
  for (int i = 0; i < c->npitch; i++)
    if (c->pitch[i] == (int)s) return;
  c->pitch[c->npitch++] = (int)s;
}

static int open_camera(struct cam *c) {
  c->vfd = open(c->dev, O_RDWR | O_NONBLOCK | O_CLOEXEC);
  if (c->vfd < 0) { out("E cannot open %s: %s", c->dev, strerror(errno)); return -1; }
  c->rdi = node_rdi(c->dev);
  struct v4l2_format f = {.type = V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE};
  if (ioctl(c->vfd, VIDIOC_G_FMT, &f)) { out("E %s: VIDIOC_G_FMT: %s", c->dev, strerror(errno)); return -1; }
  c->w = f.fmt.pix_mp.width;
  c->h = f.fmt.pix_mp.height;
  c->bpl = f.fmt.pix_mp.plane_fmt[0].bytesperline;
  if (c->w % 16 || c->h % 16 || c->w > 2048 || c->h > 2048) { out("E %s: unexpected size %dx%d", c->dev, c->w, c->h); return -1; }
  size_t len = 0;
  for (c->nb = 0; c->nb < NBUF; c->nb++) {
    struct v4l2_buffer b;
    struct v4l2_plane pl[VIDEO_MAX_PLANES];
    if (querybuf(c, c->nb, &b, pl)) break;
    if (b.memory != V4L2_MEMORY_DMABUF) { out("E %s: the buffers are not dmabufs", c->dev); return -1; }
    c->xfd[c->nb] = pl[0].m.fd;
    c->len[c->nb] = pl[0].length;
    c->seq[c->nb] = b.sequence;
    if (!len || pl[0].length < len) len = pl[0].length;
  }
  if (!c->nb) { out("E %s: no buffers (XRService not streaming)", c->dev); return -1; }
  // Candidate row pitches: V4L2's bytesperline; the buffer size over 1.5 x height (NV12) and over height; the width
  // aligned up to 32, 64, 128 and 256 bytes.
  c->npitch = 0;
  if (c->bpl > 0) add_pitch(c, (size_t)c->bpl, len);
  if (len % ((size_t)c->h * 3 / 2) == 0) add_pitch(c, len / ((size_t)c->h * 3 / 2), len);
  if (len % (size_t)c->h == 0) add_pitch(c, len / (size_t)c->h, len);
  for (size_t a = 32; a <= 256; a *= 2) add_pitch(c, ((size_t)c->w + a - 1) / a * a, len);
  if (!c->npitch) { out("E %s: buffers of %zu bytes are too small for %dx%d", c->dev, len, c->w, c->h); return -1; }
  c->stride = c->npitch == 1 ? c->pitch[0] : 0;
  c->vote = -1;
  return 0;
}

// XRService's buffers in camera order, from the lhsync_frame driver ($XDG_RUNTIME_DIR/lhsync/xrfds.sock).
static int borrow(pid_t xr) {
  int s = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
  struct sockaddr_un a = {.sun_family = AF_UNIX};
  const char *rt = getenv("XDG_RUNTIME_DIR");
  snprintf(a.sun_path, sizeof a.sun_path, "%s/lhsync/xrfds.sock", rt ? rt : "/run/user/1000");
  if (connect(s, (struct sockaddr *)&a, sizeof a)) {
    out("E the lhsync_frame SteamVR driver does not answer on %s (%s)", a.sun_path, strerror(errno));
    close(s);
    return -1;
  }
  char req[1024];
  int n = snprintf(req, sizeof req, "G"), want = 0;
  for (int k = 0; k < NCAM; k++)
    for (int i = 0; i < C[k].nb; i++) n += snprintf(req + n, sizeof req - n, " %d", C[k].xfd[i]), want++;
  req[n++] = '\n';
  if (send(s, req, n, MSG_NOSIGNAL) != n) { close(s); out("E the lhsync_frame driver closed the connection"); return -1; }
  char txt[256] = "";
  char ctl[CMSG_SPACE(sizeof(int) * NCAM * NBUF)];
  struct iovec io = {txt, sizeof txt - 1};
  struct msghdr m = {.msg_iov = &io, .msg_iovlen = 1, .msg_control = ctl, .msg_controllen = sizeof ctl};
  struct pollfd pf = {s, POLLIN, 0};
  ssize_t r = poll(&pf, 1, 3000) == 1 ? recvmsg(s, &m, MSG_CMSG_CLOEXEC) : -1;
  close(s);
  if (r <= 0) { out("E no answer from the lhsync_frame driver within 3 s"); return -1; }
  txt[r] = 0;
  int pid = 0, got = 0;
  if (sscanf(txt, "OK %d %d", &pid, &got) != 2) { out("E driver: %s", txt[0] == 'E' ? txt + 2 : txt); return -1; }
  struct cmsghdr *h = CMSG_FIRSTHDR(&m);
  int nfd = h && h->cmsg_type == SCM_RIGHTS ? (int)((h->cmsg_len - CMSG_LEN(0)) / sizeof(int)) : 0;
  int fds[NCAM * NBUF];
  if (nfd > 0) memcpy(fds, CMSG_DATA(h), sizeof(int) * (nfd < NCAM * NBUF ? nfd : NCAM * NBUF));
  if (pid != xr || got != want || nfd != want) {
    for (int i = 0; i < nfd && i < NCAM * NBUF; i++) close(fds[i]);
    out("E the driver lent %d of %d buffers of XRService %d (requested from %d)", nfd, want, pid, (int)xr);
    return -1;
  }
  int j = 0;
  for (int k = 0; k < NCAM; k++)
    for (int i = 0; i < C[k].nb; i++, j++) {
      C[k].fd[i] = fds[j];
      C[k].map[i] = mmap(NULL, C[k].len[i], PROT_READ, MAP_SHARED, fds[j], 0);
      if (C[k].map[i] == MAP_FAILED) { out("E mmap %s buffer %d: %s", C[k].dev, i, strerror(errno)); return -1; }
    }
  return 0;
}

// ---------------------------------------------------------------- frames
static void cpu_access(int fd, int end) {  // cache maintenance around CPU reads of a buffer the camera writes
  struct dma_buf_sync s = {.flags = DMA_BUF_SYNC_READ | (end ? DMA_BUF_SYNC_END : DMA_BUF_SYNC_START)};
  ioctl(fd, DMA_BUF_IOCTL_SYNC, &s);
}

static int smean(const struct cam *c, const u8 *p) {
  u32 n = (u32)(c->w * c->h), step = n / 4096, s = 0, k = 0;
  for (u32 o = step / 2; o < n; o += step) { s += p[(o / c->w) * c->stride + o % c->w]; k++; }
  return (int)(s * 10 / k);  // mean x 10
}

// The clock of the V4L2 timestamps (the buffers state MONOTONIC; measured: MONOTONIC_RAW): the one the newest frame is
// 0-200 ms behind.
static void pick_clock(double ts) {
  double raw = now_s(CLOCK_MONOTONIC_RAW) - ts, mono = now_s(CLOCK_MONOTONIC) - ts;
  ts_clock = raw >= 0 && raw < 0.2 ? CLOCK_MONOTONIC_RAW : CLOCK_MONOTONIC;
  out("I frame timestamps: CLOCK_%s (%.1f ms behind it, %.1f ms behind the other)",
      ts_clock == CLOCK_MONOTONIC_RAW ? "MONOTONIC_RAW" : "MONOTONIC", (ts_clock == CLOCK_MONOTONIC_RAW ? raw : mono) * 1e3,
      (ts_clock == CLOCK_MONOTONIC_RAW ? mono : raw) * 1e3);
}

// Mean |difference| between each sampled row and the next at row pitch s, over the first rows.
static double row_step(const struct cam *c, const u8 *p, int s, int rows) {
  u32 sum = 0, n = 0;
  for (int y = 0; y + 1 < rows; y += 4)
    for (int x = 0; x < c->w; x += 4) {
      int d = p[(size_t)y * s + x] - p[(size_t)(y + 1) * s + x];
      sum += (u32)(d < 0 ? -d : d);
      n++;
    }
  return n ? (double)sum / n : 0;
}

// The candidate pitch with the smallest row step when the second smallest is at least 1.3 x and 2 more; -1 otherwise.
static int pick_pitch(const struct cam *c, const u8 *p, char *why, size_t n) {
  int lo = c->pitch[0], hi = c->pitch[0];
  for (int i = 1; i < c->npitch; i++) {
    if (c->pitch[i] < lo) lo = c->pitch[i];
    if (c->pitch[i] > hi) hi = c->pitch[i];
  }
  int rows = (int)((long)(c->h - 1) * lo / hi), best = -1, L = 0;
  double d[NPITCH], second = 0;
  for (int i = 0; i < c->npitch; i++) {
    d[i] = row_step(c, p, c->pitch[i], rows);
    L += snprintf(why + L, n - L, "%s%d: %.1f", i ? ", " : "", c->pitch[i], d[i]);
    if (best < 0 || d[i] < d[best]) best = i;
  }
  for (int i = 0, first = 1; i < c->npitch; i++)
    if (i != best && (first || d[i] < second)) second = d[i], first = 0;
  return second >= 1.3 * d[best] && second - d[best] >= 2 ? best : -1;
}

// Counts a frame's pick: PITCH_VOTES consecutive frames picking the same pitch settle it.
static void count_pitch(struct cam *c, int v, const char *why) {
  if (++c->tries == PITCH_PATIENCE)
    out("W %s: row pitch not settled after %d frames: V4L2 says %d, row steps %s", c->dev, PITCH_PATIENCE, c->bpl, why);
  if (v < 0) return;
  if (v != c->vote) c->vote = v, c->votes = 0;
  if (++c->votes < PITCH_VOTES) return;
  c->stride = c->pitch[v];
  out("I %s: rows %d bytes apart, V4L2 says %d (row steps %s)", c->dev, c->stride, c->bpl, why);
}

// 1 when XRService queued the buffer again during the read, or its sequence changed: the read may be torn.
static int torn(struct cam *c, int i, const struct v4l2_buffer *b) {
  struct v4l2_buffer b2;
  struct v4l2_plane pl[VIDEO_MAX_PLANES];
  if (!querybuf(c, i, &b2, pl) && !(b2.flags & V4L2_BUF_FLAG_QUEUED) && b2.sequence == b->sequence) return 0;
  ntorn++;
  return 1;
}

// Marks the frames now in a camera's buffers as read: a camera read from later on starts with its next frame, not with
// frames up to its whole ring old (the frame clock is picked by the age of the first frame).
static void mark_read(struct cam *c) {
  struct v4l2_buffer b;
  struct v4l2_plane pl[VIDEO_MAX_PLANES];
  for (int i = 0; i < c->nb; i++)
    if (!querybuf(c, i, &b, pl)) c->seq[i] = b.sequence;
}

// "0, 2" for cameras 0 and 2 with sep ", ".
static void list_cameras(char *s, size_t n, unsigned mask, const char *sep) {
  size_t L = 0;
  s[0] = 0;
  for (int k = 0; k < NCAM && L < n; k++)
    if (mask >> k & 1) L += snprintf(s + L, n - L, "%s%d", L ? sep : "", k);
}

// "U <cameras>" tells lhsyncd the cameras read.
static void announce(void) {
  decided = 1;
  char u[40], rd[40];
  list_cameras(u, sizeof u, reading, ",");
  list_cameras(rd, sizeof rd, reading, ", ");
  out("U %s", u);
  out("I lhsight: reading cameras %s, short frames only", rd);
}

// The CSID's VC filters could not be read or set apart (why): of the cameras given with a backup (the upper cameras, one
// link), the first keeps its image (VC 0) and each other one is read through its backup. No more checks.
static void use_backups(const char *why) {
  vc_off = 1;
  int first = 1;
  for (int k = 0; k < NCAM; k++) {
    if (!(given >> k & 1) || backup[k] < 0) continue;
    if (first) { first = 0; continue; }
    reading &= ~(1u << k);
    int r = backup[k];
    char instead[96] = "";
    if (r < NCAM && !(reading >> r & 1)) {
      mark_read(&C[r]);
      reading |= 1u << r;
      snprintf(instead, sizeof instead, ", camera %d (%s) read instead", r, C[r].dev);
    }
    out("W %s (camera %d) may deliver another camera's image (%s): camera %d left out%s", C[k].dev, k, why, k, instead);
  }
  announce();
}

// ---------------------------------------------------------------- CSID VC filters (csid_vc.h)
// Valve's camss register ioctls on a video node: registers of the CSID behind it; S_REGS_DELAYED writes at a frame's end.
struct csid_reg { int type; u32 offset, value; };  // type 0: CSID register
struct csid_regs { u32 count; struct csid_reg *regs; };
#define VIDIOC_PRIV_G_REGS _IOWR('V', BASE_VIDIOC_PRIVATE + 2, struct csid_regs)
#define VIDIOC_PRIV_S_REGS_DELAYED _IOW('V', BASE_VIDIOC_PRIVATE + 5, struct csid_regs)

static int csid_read(int fd, u32 v[CV_NRDI]) {
  struct csid_reg r[CV_NRDI];
  for (int n = 0; n < CV_NRDI; n++) r[n] = (struct csid_reg){0, CV_CFG0(n), 0};
  struct csid_regs q = {CV_NRDI, r};
  if (ioctl(fd, VIDIOC_PRIV_G_REGS, &q)) return -1;
  for (int n = 0; n < CV_NRDI; n++) v[n] = r[n].value;
  return 0;
}

// Writes want[n] to the RDIs n in m of the CSID behind camera c (read: v), at the end of a frame, and reads them back.
// Returns 0 when they took the values; -1 with why when not.
static int set_apart(struct cam *c, u32 v[CV_NRDI], const u32 want[CV_NRDI], unsigned m, char *why, size_t nwhy) {
  struct csid_reg r[CV_NRDI];
  struct csid_regs q = {0, r};
  char what[128];
  int L = 0;
  for (int n = 0; n < CV_NRDI; n++)
    if (m >> n & 1) {
      r[q.count++] = (struct csid_reg){0, CV_CFG0(n), want[n]};
      L += snprintf(what + L, sizeof what - L, "%sRDI%d VC %u -> %u", L ? ", " : "", n, cv_vc(v[n]), cv_vc(want[n]));
    }
  const char *err = "not applied within 300 ms";
  if (ioctl(c->vfd, VIDIOC_PRIV_S_REGS_DELAYED, &q)) err = strerror(errno);
  else
    for (int t = 0; t < 60; t++) {  // applied at the end of the next frame
      usleep(5000);
      if (csid_read(c->vfd, v)) { err = strerror(errno); break; }
      int done = 1;
      for (int n = 0; n < CV_NRDI; n++)
        if (m >> n & 1 && v[n] != want[n]) done = 0;
      if (!done) continue;
      out("I %s: CSID RDIs filtered one VC, set apart: %s", c->dev, what);
      return 0;
    }
  snprintf(why, nwhy, "CSID RDIs filter one VC, not set apart through %s: %s: %s", c->dev, what, err);
  return -1;
}

// 1 when every camera given is on RDI0. RDI0 filters VC 0 on both kernels (csid_vc.h): none can be a duplicate, and their
// registers are not needed. With a camera on another RDI, an unreadable register can hide a duplicate.
static int given_on_rdi0(void) {
  for (int k = 0; k < NCAM; k++)
    if (given >> k & 1 && C[k].rdi != 0) return 0;
  return 1;
}

// Reads all RDI filters of the CSID behind each camera given and sets apart those that filter one VC; registers that
// cannot be read (unless given_on_rdi0) or set apart: backups read (use_backups). Then watches the RDIs a reset would put
// on one VC (cv_watch). The first time, decides the cameras read. Returns 1 when it changed the filters or the cameras
// read: the frames in the buffers predate the change.
static int check_csids(void) {
  if (vc_off) return 0;
  int changed = 0;
  for (int k = 0; k < NCAM; k++) {
    if (!(given >> k & 1)) continue;
    struct cam *c = &C[k];
    u32 v[CV_NRDI], want[CV_NRDI];
    char why[300];
    if (csid_read(c->vfd, v)) {
      if (given_on_rdi0()) {
        c->watch = 0;
        if (!decided) out("I %s: CSID registers not readable (%s), not needed: the cameras are on RDI0", c->dev, strerror(errno));
        continue;
      }
      snprintf(why, sizeof why, "CSID registers not readable through %s: %s", c->dev, strerror(errno));
      use_backups(why);
      return 1;
    }
    unsigned m = cv_fix(v, want);
    if (m) {
      if (set_apart(c, v, want, m, why, sizeof why)) {  // v: read back
        use_backups(why);
        return 1;
      }
      changed = 1;
    }
    c->watch = cv_watch(v);
    memcpy(c->wval, v, sizeof c->wval);
  }
  if (changed)
    for (int k = 0; k < NCAM; k++)
      if (reading >> k & 1) mark_read(&C[k]);
  if (!decided) announce();
  return changed;
}

// 1 when the watched RDIs of the CSID behind camera k still hold their values (or none are watched): one register
// read each.
static int watched_hold(int k) {
  struct cam *c = &C[k];
  if (!c->watch) return 1;
  struct csid_reg r[CV_NRDI];
  struct csid_regs q = {0, r};
  for (int n = 0; n < CV_NRDI; n++)
    if (c->watch >> n & 1) r[q.count++] = (struct csid_reg){0, CV_CFG0(n), 0};
  if (ioctl(c->vfd, VIDIOC_PRIV_G_REGS, &q)) return 0;
  for (u32 j = 0, n = 0; n < CV_NRDI; n++)
    if (c->watch >> n & 1 && r[j++].value != c->wval[n]) return 0;
  return 1;
}

static void frame(int k, int i, const struct v4l2_buffer *b) {
  struct cam *c = &C[k];
  double ts = b->timestamp.tv_sec + b->timestamp.tv_usec / 1e6;
  if (ts_clock < 0) pick_clock(ts);
  double cnow = now_s(ts_clock), mnow = now_s(CLOCK_MONOTONIC);
  u64 t_us = (u64)((ts + (mnow - cnow)) * 1e6);
  lag_sum += cnow - ts;
  lag_n++;
  cpu_access(c->fd[i], 0);
  const u8 *p = c->map[i];
  if (!c->stride) {  // pitch not settled: the frame only votes
    char why[200];
    int v = pick_pitch(c, p, why, sizeof why);
    cpu_access(c->fd[i], 1);
    if (!torn(c, i, b)) count_pitch(c, v, why);
    return;
  }
  int mean = smean(c, p);
  u32 kk = c->k++;
  int hi = c->m1 > c->m2 ? c->m1 : c->m2;
  c->m2 = c->m1;
  c->m1 = mean;
  int is_short = kk >= 2 && mean * 10 < hi * 6;
  if (!is_short) {  // long frames are not sent
    cpu_access(c->fd[i], 1);
    return;
  }
  u64 t0 = now_ns();
  for (int y = 0; y < c->h; y++) memcpy(bb.scratch + (size_t)y * c->w, p + (size_t)y * c->stride, c->w);
  cpu_access(c->fd[i], 1);
  if (torn(c, i, b)) return;
  char line[2400];
  int L = snprintf(line, sizeof line, "F %d %u %llu %d", k, b->sequence, (unsigned long long)t_us, mean);
  {
    struct bl_out o;
    int nbl = bl_scan(&bb, c->w, c->h, mean, THR, &o);
    L += snprintf(line + L, sizeof line - L, " %d", nbl);
    for (int e = 0; e < nbl && L < (int)sizeof line - 40; e++)
      L += snprintf(line + L, sizeof line - L, " %llu %llu %u %d", o.sx[e] / o.np[e], o.sy[e] / o.np[e], o.np[e], o.pk[e]);
    scan_ns += now_ns() - t0;
    nscan++;
  }
  out("%.*s", L, line);
}

static void poll_camera(int k) {
  struct cam *c = &C[k];
  npoll++;
  int idx[NBUF], n = 0;
  struct v4l2_buffer b[NBUF];
  struct v4l2_plane pl[NBUF][VIDEO_MAX_PLANES];
  for (int i = 0; i < c->nb; i++) {
    if (querybuf(c, i, &b[i], pl[i])) { out("W %s: VIDIOC_QUERYBUF: %s", c->dev, strerror(errno)); exit(4); }
    if (pl[i][0].m.fd != c->xfd[i]) { out("W %s: XRService replaced its buffers", c->dev); exit(4); }
    // A new frame: not queued, and a sequence number other than the last one read.
    if (!(b[i].flags & V4L2_BUF_FLAG_QUEUED) && b[i].sequence != c->seq[i]) idx[n++] = i;
  }
  // The VC filters of a given camera's CSID are checked after its frames are found, before they go out: the kernel sets
  // them again when a stream starts (frame sequence back to 0; the CSID powers up with one) and any process of the video
  // group can write them. All of them are read on the first frames, at a stream start and when a watched one changed;
  // else the watched ones. Frames found while two RDIs filtered one VC are dropped.
  if (n && !vc_off) {
    u32 hi = 0, hi_new = 0;  // highest sequence found; highest below the stream's top (a new stream's)
    int started = 0;
    for (int j = 0; j < n; j++) {
      u32 s = b[idx[j]].sequence;
      if (s < c->top) started = 1, hi_new = s > hi_new ? s : hi_new;
      if (s > hi) hi = s;
    }
    if (started) c->top = hi_new;
    else if (hi > c->top) c->top = hi;
    if ((!decided || started || (given >> k & 1 && !watched_hold(k))) && check_csids()) return;
  }
  for (int a = 1; a < n; a++)  // oldest first
    for (int j = a; j > 0 && b[idx[j]].sequence < b[idx[j - 1]].sequence; j--) { int t = idx[j]; idx[j] = idx[j - 1]; idx[j - 1] = t; }
  for (int j = 0; j < n; j++) {
    c->seq[idx[j]] = b[idx[j]].sequence;
    frame(k, idx[j], &b[idx[j]]);
  }
  if (n) {
    c->prev2 = c->prev;
    c->prev = c->last;
    c->last = now_s(CLOCK_MONOTONIC);
  }
}

// Next poll time of a camera: every 1 ms from 1.5 ms before the gap before the last one has passed again (gaps
// alternate, 8.4 and 21.6 ms), else from QUIET after the last frame; every 20 ms while paused.
static double due(const struct cam *c, double t) {
  if (!c->last || t - c->last > STALLED) return c->polled + 0.02;
  double gap = c->prev2 ? c->prev - c->prev2 : 0, d = c->last + (gap > QUIET + 0.0015 && gap < 0.1 ? gap - 0.0015 : QUIET);
  return d > c->polled + 0.001 ? d : c->polled + 0.001;
}

int lhsight_main(unsigned cameras, const int backups[NCAM]) {
  if (!(cameras & ((1u << NCAM) - 1))) cameras = (1u << NCAM) - 1;
  reading = given = cameras & ((1u << NCAM) - 1);
  for (int k = 0; k < NCAM; k++) backup[k] = backups ? backups[k] : -1;
  pid_t xr = xrservice_pid();
  if (!xr) { out("E XRService (the headset's tracking) is not running"); return 2; }
  if (camera_nodes(xr) != NCAM) { out("E XRService's log does not name the video nodes of its %d cameras", NCAM); return 2; }
  int maxw = 0, maxh = 0;
  for (int k = 0; k < NCAM; k++) {
    if (open_camera(&C[k])) return 2;
    if (C[k].w > maxw) maxw = C[k].w;
    if (C[k].h > maxh) maxh = C[k].h;
  }
  if (borrow(xr)) return 2;
  int pidfd = (int)syscall(SYS_pidfd_open, xr, 0);
  int ncell = (maxw / 16) * (maxh / 16);
  bb.scratch = aligned_alloc(64, (size_t)maxw * maxh);
  bb.cells = malloc((size_t)ncell * sizeof *bb.cells);
  bb.lab = malloc((size_t)ncell * sizeof *bb.lab);
  bb.hot = malloc((size_t)ncell);
  bb.hot_cap = ncell;
  if (!bb.scratch || !bb.cells || !bb.lab || !bb.hot) { out("E out of memory"); return 2; }
  char desc[400];
  int L = 0;
  for (int k = 0; k < NCAM; k++)
    L += snprintf(desc + L, sizeof desc - L, "%s%d %s %dx%d bpl %d %zu B x%d", k ? ", " : "", k, C[k].dev, C[k].w, C[k].h,
                  C[k].bpl, C[k].len[0], C[k].nb);
  out("I lhsight: XRService %d, cameras %s", (int)xr, desc);
  double next_beat = now_s(CLOCK_MONOTONIC) + 1;
  for (;;) {
    double t = now_s(CLOCK_MONOTONIC), wake = t + 0.02;
    for (int k = 0; k < NCAM; k++) {
      if (!(reading >> k & 1)) continue;
      struct cam *c = &C[k];
      if (t >= due(c, t)) {
        poll_camera(k);
        c->polled = t = now_s(CLOCK_MONOTONIC);
      }
      double d = due(c, t);
      if (d < wake) wake = d;
    }
    t = now_s(CLOCK_MONOTONIC);
    if (t >= next_beat) {
      next_beat = t + 1;
      struct pollfd pf = {pidfd, POLLIN, 0};
      if (pidfd >= 0 && poll(&pf, 1, 0) == 1) { out("W XRService exited"); return 3; }
      out("T %llu scans %u scan_us %.0f torn %u polls %u lag_us %.0f", (unsigned long long)(t * 1e6), nscan,
          nscan ? scan_ns / 1e3 / nscan : 0.0, ntorn, npoll, lag_n ? lag_sum / lag_n * 1e6 : 0.0);
      lag_sum = 0;
      lag_n = 0;
    }
    if (wake > t) usleep((useconds_t)((wake - t) * 1e6));
  }
}
