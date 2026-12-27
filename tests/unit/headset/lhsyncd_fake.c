/* headsets/common/lhsyncd.c with a fake headset behind it, on ports the test picks (lhsyncd_test.cpp). */
#define _GNU_SOURCE
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include "headsets/common/headset.h"
#include "headsets/common/link_lines.h"
#include "lhsyncd_fake.h"

struct fake_headset fake;

static pid_t reader;

/* A reader with a last line writes it and exits between lhsyncd's poll() and its waitpid(). */
static pid_t waitpid_after_last_line(pid_t pid, int *st, int options) {
  if (pid == reader && fake.last_line) {
    kill(pid, SIGUSR1);
    options = 0;
  }
  return waitpid(pid, st, options);
}

#undef LL_TCP_PORT
#undef LL_UDP_PORT
#define LL_TCP_PORT fake.port
#define LL_UDP_PORT fake.port
#define waitpid waitpid_after_last_line
#define main lhsyncd_main
#include "headsets/common/lhsyncd.c"
#undef main
#undef waitpid

void fake_lhsyncd_run(void) {
  char name[] = "lhsyncd", *argv[] = {name, NULL};
  _exit(lhsyncd_main(1, argv));
}

const char *const hs_capture_name = "fake";

void hs_log(const char *line) { (void)line; }
void hs_init(int argc, char **argv) { (void)argc, (void)argv; }

void hs_device_info(char *s, char *m, char *f, size_t n) {
  snprintf(s, n, "S1");
  snprintf(m, n, "Fake");
  snprintf(f, n, "1");
}

int hs_calibration(char **data, size_t *len, char *name, size_t n, const char *use) {
  (void)use;
  *data = strdup("{}\n");
  *len = 3;
  snprintf(name, n, "fake.json");
  return 0;
}

pid_t hs_capture_start(int out_fd, char *msg, size_t n) {
  if (fake.failed_forks > 0) {
    fake.failed_forks--;
    errno = EAGAIN;
    return -1;
  }
  sigset_t usr1;
  sigemptyset(&usr1);
  sigaddset(&usr1, SIGUSR1);
  sigprocmask(SIG_BLOCK, &usr1, NULL);
  reader = fork();
  if (reader == 0) {
    int s;
    signal(SIGTERM, SIG_DFL);
    sigwait(&usr1, &s);
    if (write(out_fd, fake.last_line, strlen(fake.last_line)) < 0) _exit(1);
    _exit(2);
  }
  snprintf(msg, n, "reader started");
  return reader;
}

int hs_self_check(char *msg, size_t n) {
  if (n) msg[0] = 0;
  return 0;
}

const char *hs_updater(void) { return NULL; }
const char *hs_relay_key(void) { return NULL; }
void hs_relay_line(const char *line, size_t len) { (void)line, (void)len; }
void hs_relay_end(void) {}
