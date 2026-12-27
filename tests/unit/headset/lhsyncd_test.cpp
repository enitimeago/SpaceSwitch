// headsets/common/lhsyncd.c in a process of its own, with the fake headset of lhsyncd_fake.c, and a PC on loopback.
#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

#include <chrono>
#include <string>
#include <thread>

#include "lhsyncd_fake.h"
#include "third_party/doctest/doctest.h"

namespace {

double Now() {
  using namespace std::chrono;
  return duration<double>(steady_clock::now().time_since_epoch()).count();
}

sockaddr_in Loopback(int port) {
  sockaddr_in a{};
  a.sin_family = AF_INET;
  a.sin_port = htons((uint16_t)port);
  a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  return a;
}

int FreePort() {
  int s = socket(AF_INET, SOCK_STREAM, 0);
  sockaddr_in a = Loopback(0);
  socklen_t n = sizeof a;
  REQUIRE(bind(s, (sockaddr *)&a, sizeof a) == 0);
  REQUIRE(getsockname(s, (sockaddr *)&a, &n) == 0);
  close(s);
  return ntohs(a.sin_port);
}

// lhsyncd in a child process and one connection to it.
struct Daemon {
  pid_t pid = -1;
  int fd = -1;
  std::string got;

  explicit Daemon(fake_headset headset) {
    headset.port = FreePort();
    fake = headset;
    pid = fork();
    if (pid == 0) fake_lhsyncd_run();
    sockaddr_in a = Loopback(headset.port);
    for (double end = Now() + 5; Now() < end;) {
      fd = socket(AF_INET, SOCK_STREAM, 0);
      if (connect(fd, (sockaddr *)&a, sizeof a) == 0) return;
      close(fd);
      fd = -1;
      std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
  }
  ~Daemon() {
    if (fd >= 0) close(fd);
    kill(pid, SIGTERM);
    waitpid(pid, nullptr, 0);
  }

  // true when text arrives within the time.
  bool Receives(const std::string &text, double seconds) {
    for (double end = Now() + seconds; got.find(text) == std::string::npos;) {
      int left = (int)((end - Now()) * 1000);
      pollfd p{fd, POLLIN, 0};
      if (left <= 0 || poll(&p, 1, left) <= 0) return false;
      char b[4096];
      ssize_t n = recv(fd, b, sizeof b, 0);
      if (n <= 0) return false;
      got.append(b, (size_t)n);
    }
    return true;
  }
};

}  // namespace

TEST_CASE("lhsyncd: a camera reader that could not be started is started again while the PC stays connected") {
  fake_headset h{};
  h.failed_forks = 1;
  Daemon d(h);
  REQUIRE(d.fd >= 0);
  CHECK(d.Receives("\nE capture_failed fork: ", 2));
  CHECK(d.Receives("\nI lhsyncd: reader started\n", 8));
}

TEST_CASE("lhsyncd: the last line of a camera reader that exits reaches the PC") {
  fake_headset h{};
  h.last_line = "E XRService is not running\n";
  Daemon d(h);
  REQUIRE(d.fd >= 0);
  REQUIRE(d.Receives("\nW lhsight exited", 5));
  CHECK(d.got.find("\nE XRService is not running\n") != std::string::npos);
}
