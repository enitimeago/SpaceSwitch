#include <arpa/inet.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cerrno>
#include <cstring>
#include <vector>

#include "platform/clock.h"
#include "platform/linux/fd.h"
#include "platform/net.h"

namespace lhsync {
namespace platform {

using lnx::CloseFd;
using lnx::SetError;
using lnx::WaitFd;

namespace {

sockaddr_in Addr(uint32_t addr, uint16_t port) {
  sockaddr_in a{};
  a.sin_family = AF_INET;
  a.sin_port = htons(port);
  a.sin_addr.s_addr = htonl(addr);
  return a;
}

uint16_t BoundPort(int fd) {
  sockaddr_in a{};
  socklen_t len = sizeof a;
  if (getsockname(fd, (sockaddr *)&a, &len) != 0) return 0;
  return ntohs(a.sin_port);
}

void CloseIntFd(intptr_t &fd) {
  int f = (int)fd;
  CloseFd(f);
  fd = -1;
}

}  // namespace

bool ResolveIpv4(const std::string &host, uint32_t &addr) {
  if (ParseIpv4(host, addr)) return true;
  addrinfo hint{}, *res = nullptr;
  hint.ai_family = AF_INET;
  if (getaddrinfo(host.c_str(), nullptr, &hint, &res) != 0 || !res) return false;
  addr = ntohl(((sockaddr_in *)res->ai_addr)->sin_addr.s_addr);
  freeaddrinfo(res);
  return true;
}

std::vector<Ipv4Interface> ListIpv4Interfaces() {
  std::vector<Ipv4Interface> out;
  ifaddrs *list = nullptr;
  if (getifaddrs(&list) != 0) return out;
  for (ifaddrs *i = list; i; i = i->ifa_next) {
    if (!i->ifa_addr || i->ifa_addr->sa_family != AF_INET) continue;
    if (!(i->ifa_flags & IFF_UP)) continue;
    Ipv4Interface it;
    it.address = ntohl(((sockaddr_in *)i->ifa_addr)->sin_addr.s_addr);
    it.netmask = i->ifa_netmask ? ntohl(((sockaddr_in *)i->ifa_netmask)->sin_addr.s_addr) : 0xFFFFFFFFu;
    int bits = 0;
    for (uint32_t m = it.netmask; m & 0x80000000u; m <<= 1) bits++;
    it.prefix_length = bits;
    it.broadcast = it.address | ~it.netmask;
    it.loopback = (i->ifa_flags & IFF_LOOPBACK) != 0;
    out.push_back(it);
  }
  freeifaddrs(list);
  return out;
}

// ---- TcpStream

bool TcpStream::Connect(uint32_t addr, uint16_t port, double timeout_s, std::string *error) {
  Close();
  int s = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, IPPROTO_TCP);
  if (s < 0) {
    SetError(error, "socket");
    return false;
  }
  fd_ = s;
  sockaddr_in a = Addr(addr, port);
  if (connect(s, (sockaddr *)&a, sizeof a) != 0 && errno != EINPROGRESS) {
    SetError(error, "connect");
    Close();
    return false;
  }
  int w = WaitFd(s, POLLOUT, timeout_s);
  if (w <= 0) {
    if (error) *error = w == 0 ? "connect timed out" : "connect refused";
    Close();
    return false;
  }
  int soerr = 0;
  socklen_t len = sizeof soerr;
  getsockopt(s, SOL_SOCKET, SO_ERROR, &soerr, &len);
  if (soerr != 0) {
    if (error) *error = std::string("connect failed (") + strerror(soerr) + ")";
    Close();
    return false;
  }
  int on = 1;
  setsockopt(s, IPPROTO_TCP, TCP_NODELAY, &on, sizeof on);
  setsockopt(s, SOL_SOCKET, SO_KEEPALIVE, &on, sizeof on);
  peer_addr_ = addr;
  peer_port_ = port;
  return true;
}

int TcpStream::Read(void *buf, size_t size, double timeout_s) {
  if (fd_ == -1) return -1;
  int w = WaitFd((int)fd_, POLLIN, timeout_s);
  if (w < 0) return -1;
  if (w == 0) return 0;
  ssize_t n = recv((int)fd_, buf, size > 0x7FFFFFFF ? 0x7FFFFFFF : size, 0);
  if (n > 0) return (int)n;
  if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)) return 0;
  return -1;
}

bool TcpStream::WriteAll(const void *data, size_t size, double timeout_s) {
  if (fd_ == -1) return false;
  const char *p = (const char *)data;
  double end = MonotonicSeconds() + timeout_s;
  while (size > 0) {
    ssize_t n = send((int)fd_, p, size, MSG_NOSIGNAL);
    if (n > 0) {
      p += n;
      size -= (size_t)n;
      continue;
    }
    if (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR) return false;
    double left = timeout_s < 0 ? -1 : end - MonotonicSeconds();
    if (timeout_s >= 0 && left <= 0) return false;
    if (WaitFd((int)fd_, POLLOUT, left) <= 0) return false;
  }
  return true;
}

void TcpStream::Close() { CloseIntFd(fd_); }

// ---- TcpListener

bool TcpListener::Listen(uint32_t addr, uint16_t port, int backlog, std::string *error) {
  Close();
  int s = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, IPPROTO_TCP);
  if (s < 0) {
    SetError(error, "socket");
    return false;
  }
  fd_ = s;
  int on = 1;
  setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &on, sizeof on);
  sockaddr_in a = Addr(addr, port);
  if (bind(s, (sockaddr *)&a, sizeof a) != 0) {
    SetError(error, "bind");
    Close();
    return false;
  }
  if (listen(s, backlog) != 0) {
    SetError(error, "listen");
    Close();
    return false;
  }
  port_ = BoundPort(s);
  return true;
}

bool TcpListener::Accept(TcpStream &out, double timeout_s) {
  if (fd_ == -1) return false;
  if (WaitFd((int)fd_, POLLIN, timeout_s) <= 0) return false;
  sockaddr_in a{};
  socklen_t len = sizeof a;
  int c = accept4((int)fd_, (sockaddr *)&a, &len, SOCK_CLOEXEC | SOCK_NONBLOCK);
  if (c < 0) return false;
  int on = 1;
  setsockopt(c, IPPROTO_TCP, TCP_NODELAY, &on, sizeof on);
  out.Close();
  out.fd_ = c;
  out.peer_addr_ = ntohl(a.sin_addr.s_addr);
  out.peer_port_ = ntohs(a.sin_port);
  return true;
}

void TcpListener::Close() { CloseIntFd(fd_); }

// ---- UdpSocket

bool UdpSocket::Open(uint32_t addr, uint16_t port, bool broadcast, std::string *error) {
  Close();
  int s = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC | SOCK_NONBLOCK, IPPROTO_UDP);
  if (s < 0) {
    SetError(error, "socket");
    return false;
  }
  fd_ = s;
  if (broadcast) {
    int on = 1;
    setsockopt(s, SOL_SOCKET, SO_BROADCAST, &on, sizeof on);
  }
  sockaddr_in a = Addr(addr, port);
  if (bind(s, (sockaddr *)&a, sizeof a) != 0) {
    SetError(error, "bind");
    Close();
    return false;
  }
  port_ = BoundPort(s);
  return true;
}

bool UdpSocket::SendTo(uint32_t addr, uint16_t port, const void *data, size_t size) {
  if (fd_ == -1) return false;
  sockaddr_in a = Addr(addr, port);
  ssize_t n = sendto((int)fd_, data, size, MSG_NOSIGNAL, (sockaddr *)&a, sizeof a);
  return n == (ssize_t)size;
}

int UdpSocket::RecvFrom(void *buf, size_t size, double timeout_s, uint32_t *from_addr, uint16_t *from_port) {
  if (fd_ == -1) return -1;
  int w = WaitFd((int)fd_, POLLIN, timeout_s);
  if (w <= 0) return w;
  sockaddr_in a{};
  socklen_t len = sizeof a;
  ssize_t n = recvfrom((int)fd_, buf, size, 0, (sockaddr *)&a, &len);
  if (n < 0) return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR || errno == ECONNREFUSED ? 0 : -1;
  if (n == 0) return 0;
  if (from_addr) *from_addr = ntohl(a.sin_addr.s_addr);
  if (from_port) *from_port = ntohs(a.sin_port);
  return (int)n;
}

void UdpSocket::Close() { CloseIntFd(fd_); }

}  // namespace platform
}  // namespace lhsync
