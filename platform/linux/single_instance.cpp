#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include <atomic>
#include <cerrno>
#include <cstddef>
#include <cstring>
#include <thread>

#include "platform/linux/fd.h"
#include "platform/single_instance.h"

namespace lhsync {
namespace platform {

std::string AppInstanceName() { return "lhsync-app-" + std::to_string((unsigned long)getuid()); }

struct SingleInstance::Impl {
  int listen_fd = -1;
  int wake_r = -1, wake_w = -1;
  std::thread waiter;
};

SingleInstance::SingleInstance() : impl_(std::make_unique<Impl>()) {}
SingleInstance::~SingleInstance() { Release(); }

bool SingleInstance::Acquire(const std::string &name, std::function<void()> on_signal, std::string *error) {
  Release();
  Impl &d = *impl_;
  sockaddr_un a;
  memset(&a, 0, sizeof a);
  a.sun_family = AF_UNIX;
  if (name.empty() || name.size() + 1 > sizeof a.sun_path) {
    if (error) *error = "instance name too long";
    return false;
  }
  memcpy(a.sun_path + 1, name.data(), name.size());
  socklen_t len = (socklen_t)(offsetof(sockaddr_un, sun_path) + 1 + name.size());

  int s = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
  if (s < 0) {
    lnx::SetError(error, "socket");
    return false;
  }
  if (bind(s, (sockaddr *)&a, len) != 0) {
    int e = errno;
    close(s);
    if (e != EADDRINUSE) {
      errno = e;
      lnx::SetError(error, "bind");
      return false;
    }
    int c = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (c >= 0) {
      if (connect(c, (sockaddr *)&a, len) == 0) {
        ssize_t w = send(c, "show\n", 5, MSG_NOSIGNAL);
        (void)w;
      }
      close(c);
    }
    return false;
  }
  if (listen(s, 4) != 0) {
    lnx::SetError(error, "listen");
    close(s);
    return false;
  }
  int p[2];
  if (pipe2(p, O_CLOEXEC | O_NONBLOCK) != 0) {
    lnx::SetError(error, "pipe");
    close(s);
    return false;
  }
  d.listen_fd = s;
  d.wake_r = p[0];
  d.wake_w = p[1];
  int lfd = s, wfd = p[0];
  d.waiter = std::thread([lfd, wfd, on_signal] {
    for (;;) {
      pollfd fds[2] = {{wfd, POLLIN, 0}, {lfd, POLLIN, 0}};
      int r = poll(fds, 2, -1);
      if (r < 0 && errno == EINTR) continue;
      if (r < 0 || (fds[0].revents & POLLIN)) return;
      if (!(fds[1].revents & POLLIN)) continue;
      int c = accept4(lfd, nullptr, nullptr, SOCK_CLOEXEC);
      if (c < 0) continue;
      ucred cred{};
      socklen_t cl = sizeof cred;
      bool same = getsockopt(c, SOL_SOCKET, SO_PEERCRED, &cred, &cl) == 0 && cred.uid == getuid();
      close(c);
      if (same && on_signal) on_signal();
    }
  });
  return true;
}

void SingleInstance::Release() {
  Impl &d = *impl_;
  if (d.waiter.joinable()) {
    char b = 1;
    ssize_t w = write(d.wake_w, &b, 1);
    (void)w;
    d.waiter.join();
  }
  lnx::CloseFd(d.listen_fd);
  lnx::CloseFd(d.wake_r);
  lnx::CloseFd(d.wake_w);
}

bool SingleInstance::held() const { return impl_->listen_fd >= 0; }

}  // namespace platform
}  // namespace lhsync
