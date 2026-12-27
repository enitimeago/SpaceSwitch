// Control endpoint on an abstract Unix stream socket.
#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include <atomic>
#include <cerrno>
#include <cstddef>
#include <cstring>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

#include "platform/clock.h"
#include "platform/detail/client_table.h"
#include "platform/detail/line_splitter.h"
#include "platform/endpoint.h"
#include "platform/linux/fd.h"

namespace lhsync {
namespace platform {

using detail::LineSplitter;
using lnx::CloseFd;
using lnx::WaitFd;

namespace {

constexpr size_t kReadChunk = 16 * 1024;

// Abstract address "\0<name>"; *len is the address length. false when the name does not fit.
bool AbstractAddr(const std::string &name, sockaddr_un &a, socklen_t *len) {
  memset(&a, 0, sizeof a);
  a.sun_family = AF_UNIX;
  if (name.empty() || name.size() + 1 > sizeof a.sun_path) return false;
  memcpy(a.sun_path + 1, name.data(), name.size());
  *len = (socklen_t)(offsetof(sockaddr_un, sun_path) + 1 + name.size());
  return true;
}

}  // namespace

std::string ControlEndpointName() { return "lhsync-" + std::to_string((unsigned long)getuid()); }

// ---- EndpointServer

struct ServerClient {
  EndpointServer::ClientId id = 0;
  int fd = -1;
  LineSplitter split{kMaxLineBytes};
  // Under mutex:
  std::string out;
  bool drop = false;
  EndpointDrop reason = EndpointDrop::kClosed;
  size_t queued() const { return out.size(); }
};

struct EndpointServer::Impl : detail::ClientTable<ServerClient> {
  using Client = ServerClient;

  size_t max_clients, max_queued;
  Handler *handler = nullptr;
  std::thread thread;
  int listen_fd = -1;
  int wake_r = -1, wake_w = -1;
  std::atomic<bool> stop{false};
  uint64_t next_id = 1;

  Impl(size_t mc, size_t mq) : max_clients(mc), max_queued(mq) {}

  void Wake() {
    char b = 1;
    ssize_t r = write(wake_w, &b, 1);
    (void)r;
  }

  void AcceptClients() {
    for (;;) {
      int c = accept4(listen_fd, nullptr, nullptr, SOCK_CLOEXEC | SOCK_NONBLOCK);
      if (c < 0) return;
      ucred cred{};
      socklen_t len = sizeof cred;
      bool same_user = getsockopt(c, SOL_SOCKET, SO_PEERCRED, &cred, &len) == 0 && cred.uid == getuid();
      size_t count;
      {
        std::lock_guard<std::mutex> g(m);
        count = clients.size();
      }
      if (!same_user || count >= max_clients) {
        refused++;
        close(c);
        continue;
      }
      auto cl = std::make_unique<Client>();
      cl->id = next_id++;
      cl->fd = c;
      ClientId id = cl->id;
      {
        std::lock_guard<std::mutex> g(m);
        clients.push_back(std::move(cl));
      }
      if (handler) handler->OnConnect(id);
    }
  }

  void ServiceRead(Client &c) {
    char buf[kReadChunk];
    for (;;) {
      ssize_t n = recv(c.fd, buf, sizeof buf, 0);
      if (n == 0) {
        MarkDrop(c, EndpointDrop::kClosed);
        return;
      }
      if (n < 0) {
        if (errno == EINTR) continue;
        if (errno != EAGAIN && errno != EWOULDBLOCK) MarkDrop(c, EndpointDrop::kClosed);
        return;
      }
      std::vector<std::string> lines;
      bool ok = c.split.Feed(buf, (size_t)n, [&](const std::string &l) { lines.push_back(l); });
      for (auto &l : lines)
        if (handler) handler->OnLine(c.id, l);
      if (!ok) {
        MarkDrop(c, EndpointDrop::kLineTooLong);
        return;
      }
    }
  }

  void ServiceWrite(Client &c) {
    std::lock_guard<std::mutex> g(m);
    while (!c.drop && !c.out.empty()) {
      ssize_t n = send(c.fd, c.out.data(), c.out.size(), MSG_NOSIGNAL);
      if (n > 0) {
        c.out.erase(0, (size_t)n);
        continue;
      }
      if (n < 0 && errno == EINTR) continue;
      if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) return;
      c.drop = true;
      c.reason = EndpointDrop::kClosed;
    }
  }

  void RemoveDropped(bool stopping) {
    for (;;) {
      std::unique_ptr<Client> gone = TakeDropped(stopping);
      if (!gone) return;
      CloseFd(gone->fd);
      if (handler) handler->OnDisconnect(gone->id, gone->reason);
    }
  }

  void Run() {
    while (!stop) {
      std::vector<pollfd> fds;
      std::vector<Client *> list;
      fds.push_back({wake_r, POLLIN, 0});
      fds.push_back({listen_fd, POLLIN, 0});
      {
        std::lock_guard<std::mutex> g(m);
        for (auto &c : clients) {
          short ev = POLLIN;
          if (!c->out.empty()) ev |= POLLOUT;
          fds.push_back({c->fd, ev, 0});
          list.push_back(c.get());
        }
      }
      int r = poll(fds.data(), fds.size(), 1000);
      if (r < 0 && errno != EINTR) break;
      if (stop) break;
      if (fds[0].revents & POLLIN) {
        char b[64];
        while (read(wake_r, b, sizeof b) > 0) {
        }
      }
      if (fds[1].revents & POLLIN) AcceptClients();
      for (size_t i = 0; i < list.size(); i++) {
        short re = fds[i + 2].revents;
        if (re & (POLLIN | POLLHUP | POLLERR)) ServiceRead(*list[i]);
        ServiceWrite(*list[i]);
      }
      RemoveDropped(false);
    }
    RemoveDropped(true);
  }
};

EndpointServer::EndpointServer(size_t max_clients, size_t max_queued_bytes)
    : impl_(std::make_unique<Impl>(max_clients, max_queued_bytes)) {}

EndpointServer::~EndpointServer() { Stop(); }

bool EndpointServer::Start(const std::string &name, Handler *handler, bool *in_use, std::string *error) {
  if (in_use) *in_use = false;
  Impl &d = *impl_;
  if (d.thread.joinable()) {
    if (error) *error = "already started";
    return false;
  }
  sockaddr_un a;
  socklen_t len;
  if (!AbstractAddr(name, a, &len)) {
    if (error) *error = "endpoint name too long";
    return false;
  }
  int s = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
  if (s < 0) {
    lnx::SetError(error, "socket");
    return false;
  }
  if (bind(s, (sockaddr *)&a, len) != 0) {
    if (errno == EADDRINUSE) {
      if (in_use) *in_use = true;
      if (error) *error = "endpoint in use";
    } else {
      lnx::SetError(error, "bind");
    }
    close(s);
    return false;
  }
  if (listen(s, 8) != 0) {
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
  d.handler = handler;
  d.stop = false;
  d.thread = std::thread([&d] { d.Run(); });
  return true;
}

void EndpointServer::Stop() {
  Impl &d = *impl_;
  if (!d.thread.joinable()) return;
  d.stop = true;
  d.Wake();
  d.thread.join();
  CloseFd(d.listen_fd);
  CloseFd(d.wake_r);
  CloseFd(d.wake_w);
}

bool EndpointServer::Send(ClientId id, const std::string &line) {
  Impl &d = *impl_;
  return d.QueueLine(id, line, d.max_queued, [&d] { d.Wake(); });
}

void EndpointServer::Broadcast(const std::string &line) {
  for (ClientId id : impl_->ClientIds()) Send(id, line);
}

void EndpointServer::Disconnect(ClientId id) {
  Impl &d = *impl_;
  d.MarkDisconnect(id, [&d] { d.Wake(); });
}

size_t EndpointServer::client_count() const { return impl_->LiveCount(); }

uint64_t EndpointServer::refused_count() const { return impl_->refused.load(); }

// ---- EndpointClient

struct EndpointClient::Impl {
  int fd = -1;
  bool closed = false;
  LineSplitter split{kMaxLineBytes};
};

EndpointClient::EndpointClient() : impl_(std::make_unique<Impl>()) {}
EndpointClient::~EndpointClient() { Close(); }

bool EndpointClient::Connect(const std::string &name, double timeout_s, std::string *error) {
  Close();
  Impl &d = *impl_;
  d.closed = false;
  sockaddr_un a;
  socklen_t len;
  if (!AbstractAddr(name, a, &len)) {
    if (error) *error = "endpoint name too long";
    return false;
  }
  double end = MonotonicSeconds() + timeout_s;
  for (;;) {
    int s = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (s < 0) {
      lnx::SetError(error, "socket");
      return false;
    }
    if (connect(s, (sockaddr *)&a, len) == 0) {
      lnx::SetNonBlocking(s);
      d.fd = s;
      return true;
    }
    int e = errno;
    close(s);
    // EAGAIN: the listen backlog is full.
    if (e != EAGAIN || (timeout_s >= 0 && MonotonicSeconds() >= end)) {
      if (error) *error = e == ECONNREFUSED ? "no server" : std::string("connect failed (") + strerror(e) + ")";
      return false;
    }
    SleepMs(10);
  }
}

bool EndpointClient::SendLine(const std::string &line, double timeout_s) {
  Impl &d = *impl_;
  if (d.fd < 0 || d.closed) return false;
  std::string data = line + "\n";
  const char *p = data.data();
  size_t left_bytes = data.size();
  double end = MonotonicSeconds() + timeout_s;
  while (left_bytes > 0) {
    ssize_t n = send(d.fd, p, left_bytes, MSG_NOSIGNAL);
    if (n > 0) {
      p += n;
      left_bytes -= (size_t)n;
      continue;
    }
    if (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR) {
      d.closed = true;
      return false;
    }
    double left = timeout_s < 0 ? -1 : end - MonotonicSeconds();
    if (timeout_s >= 0 && left <= 0) return false;
    if (WaitFd(d.fd, POLLOUT, left) <= 0) return false;
  }
  return true;
}

int EndpointClient::ReadLine(std::string &line, double timeout_s) {
  Impl &d = *impl_;
  if (d.split.Next(line)) return 1;
  if (d.fd < 0 || d.closed) return -1;
  double end = MonotonicSeconds() + timeout_s;
  char buf[kReadChunk];
  for (;;) {
    ssize_t n = recv(d.fd, buf, sizeof buf, 0);
    if (n > 0) {
      d.split.Append(buf, (size_t)n);
      if (d.split.Next(line)) return 1;
      if (d.split.pending() > kMaxLineBytes) {
        d.closed = true;
        return -1;
      }
      continue;
    }
    if (n == 0 || (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR)) {
      d.closed = true;
      return -1;
    }
    double left = timeout_s < 0 ? -1 : end - MonotonicSeconds();
    if (timeout_s >= 0 && left <= 0) return 0;
    int w = WaitFd(d.fd, POLLIN, left);
    if (w == 0) return 0;
    if (w < 0) {
      d.closed = true;
      return -1;
    }
  }
}

void EndpointClient::Close() {
  Impl &d = *impl_;
  CloseFd(d.fd);
  d.split.Clear();
}

bool EndpointClient::is_connected() const { return impl_->fd >= 0 && !impl_->closed; }

}  // namespace platform
}  // namespace lhsync
