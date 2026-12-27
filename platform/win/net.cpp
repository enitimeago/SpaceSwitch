#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <windows.h>

#include <cstring>
#include <mutex>
#include <vector>

#include "platform/clock.h"
#include "platform/net.h"

#ifndef SIO_UDP_CONNRESET
#define SIO_UDP_CONNRESET _WSAIOW(IOC_VENDOR, 12)
#endif

namespace lhsync {
namespace platform {

namespace {

// Winsock 2.2 started once per process; never stopped.
void EnsureWinsock() {
  static std::once_flag once;
  std::call_once(once, [] {
    WSADATA wd;
    WSAStartup(MAKEWORD(2, 2), &wd);
  });
}

SOCKET S(intptr_t fd) { return (SOCKET)fd; }

void SetError(std::string *error, const char *what) {
  if (error) *error = std::string(what) + " failed (error " + std::to_string(WSAGetLastError()) + ")";
}

sockaddr_in Addr(uint32_t addr, uint16_t port) {
  sockaddr_in a{};
  a.sin_family = AF_INET;
  a.sin_port = htons(port);
  a.sin_addr.s_addr = htonl(addr);
  return a;
}

// 1 ready, 0 timeout, -1 error. want_write selects writability (and the error set, for connect).
int Wait(intptr_t fd, bool want_write, double timeout_s) {
  fd_set set, err;
  FD_ZERO(&set);
  FD_SET(S(fd), &set);
  FD_ZERO(&err);
  FD_SET(S(fd), &err);
  timeval tv{}, *ptv = nullptr;
  if (timeout_s >= 0) {
    tv.tv_sec = (long)timeout_s;
    tv.tv_usec = (long)((timeout_s - (double)tv.tv_sec) * 1e6);
    ptv = &tv;
  }
  int r = want_write ? select(0, nullptr, &set, &err, ptv) : select(0, &set, nullptr, &err, ptv);
  if (r < 0) return -1;
  if (r == 0) return 0;
  if (FD_ISSET(S(fd), &err) && !FD_ISSET(S(fd), &set)) return -1;
  return 1;
}

void CloseFd(intptr_t &fd) {
  if (fd != -1) closesocket(S(fd));
  fd = -1;
}

uint16_t BoundPort(intptr_t fd) {
  sockaddr_in a{};
  int len = sizeof a;
  if (getsockname(S(fd), (sockaddr *)&a, &len) != 0) return 0;
  return ntohs(a.sin_port);
}

}  // namespace

bool ResolveIpv4(const std::string &host, uint32_t &addr) {
  if (ParseIpv4(host, addr)) return true;
  EnsureWinsock();
  addrinfo hint{}, *res = nullptr;
  hint.ai_family = AF_INET;
  if (getaddrinfo(host.c_str(), nullptr, &hint, &res) != 0 || !res) return false;
  addr = ntohl(((sockaddr_in *)res->ai_addr)->sin_addr.s_addr);
  freeaddrinfo(res);
  return true;
}

std::vector<Ipv4Interface> ListIpv4Interfaces() {
  std::vector<Ipv4Interface> out;
  const ULONG flags = GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER;
  ULONG size = 16384;
  std::vector<unsigned char> buf;
  ULONG rc = ERROR_BUFFER_OVERFLOW;
  for (int i = 0; i < 4 && rc == ERROR_BUFFER_OVERFLOW; i++) {
    buf.resize(size);
    rc = GetAdaptersAddresses(AF_INET, flags, nullptr, (IP_ADAPTER_ADDRESSES *)buf.data(), &size);
  }
  if (rc != NO_ERROR) return out;
  for (auto *a = (IP_ADAPTER_ADDRESSES *)buf.data(); a; a = a->Next) {
    if (a->OperStatus != IfOperStatusUp) continue;
    for (auto *u = a->FirstUnicastAddress; u; u = u->Next) {
      auto *sin = (sockaddr_in *)u->Address.lpSockaddr;
      if (!sin || sin->sin_family != AF_INET) continue;
      Ipv4Interface it;
      it.address = ntohl(sin->sin_addr.s_addr);
      it.prefix_length = u->OnLinkPrefixLength > 32 ? 32 : (int)u->OnLinkPrefixLength;
      it.netmask = it.prefix_length == 0 ? 0 : 0xFFFFFFFFu << (32 - it.prefix_length);
      it.broadcast = it.address | ~it.netmask;
      it.loopback = a->IfType == IF_TYPE_SOFTWARE_LOOPBACK || (it.address >> 24) == 127;
      out.push_back(it);
    }
  }
  return out;
}

// ---- TcpStream

bool TcpStream::Connect(uint32_t addr, uint16_t port, double timeout_s, std::string *error) {
  Close();
  EnsureWinsock();
  SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
  if (s == INVALID_SOCKET) {
    SetError(error, "socket");
    return false;
  }
  fd_ = (intptr_t)s;
  u_long nb = 1;
  ioctlsocket(s, FIONBIO, &nb);
  sockaddr_in a = Addr(addr, port);
  if (connect(s, (sockaddr *)&a, sizeof a) != 0 && WSAGetLastError() != WSAEWOULDBLOCK) {
    SetError(error, "connect");
    Close();
    return false;
  }
  int w = Wait(fd_, true, timeout_s);
  if (w <= 0) {
    if (error) *error = w == 0 ? "connect timed out" : "connect refused";
    Close();
    return false;
  }
  int soerr = 0, len = sizeof soerr;
  getsockopt(s, SOL_SOCKET, SO_ERROR, (char *)&soerr, &len);
  if (soerr != 0) {
    if (error) *error = "connect failed (error " + std::to_string(soerr) + ")";
    Close();
    return false;
  }
  BOOL on = TRUE;
  setsockopt(s, IPPROTO_TCP, TCP_NODELAY, (const char *)&on, sizeof on);
  setsockopt(s, SOL_SOCKET, SO_KEEPALIVE, (const char *)&on, sizeof on);
  peer_addr_ = addr;
  peer_port_ = port;
  return true;
}

int TcpStream::Read(void *buf, size_t size, double timeout_s) {
  if (fd_ == -1) return -1;
  int w = Wait(fd_, false, timeout_s);
  if (w < 0) return -1;
  if (w == 0) return 0;
  int n = recv(S(fd_), (char *)buf, (int)(size > 0x7FFFFFFF ? 0x7FFFFFFF : size), 0);
  if (n > 0) return n;
  if (n < 0 && WSAGetLastError() == WSAEWOULDBLOCK) return 0;
  return -1;
}

bool TcpStream::WriteAll(const void *data, size_t size, double timeout_s) {
  if (fd_ == -1) return false;
  const char *p = (const char *)data;
  double end = MonotonicSeconds() + timeout_s;
  while (size > 0) {
    int n = send(S(fd_), p, (int)(size > 0x7FFFFFFF ? 0x7FFFFFFF : size), 0);
    if (n > 0) {
      p += n;
      size -= (size_t)n;
      continue;
    }
    if (n < 0 && WSAGetLastError() != WSAEWOULDBLOCK) return false;
    double left = timeout_s < 0 ? -1 : end - MonotonicSeconds();
    if (timeout_s >= 0 && left <= 0) return false;
    if (Wait(fd_, true, left) <= 0) return false;
  }
  return true;
}

void TcpStream::Close() { CloseFd(fd_); }

// ---- TcpListener

bool TcpListener::Listen(uint32_t addr, uint16_t port, int backlog, std::string *error) {
  Close();
  EnsureWinsock();
  SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
  if (s == INVALID_SOCKET) {
    SetError(error, "socket");
    return false;
  }
  fd_ = (intptr_t)s;
  BOOL on = TRUE;
  setsockopt(s, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, (const char *)&on, sizeof on);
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
  u_long nb = 1;
  ioctlsocket(s, FIONBIO, &nb);
  port_ = BoundPort(fd_);
  return true;
}

bool TcpListener::Accept(TcpStream &out, double timeout_s) {
  if (fd_ == -1) return false;
  if (Wait(fd_, false, timeout_s) <= 0) return false;
  sockaddr_in a{};
  int len = sizeof a;
  SOCKET c = accept(S(fd_), (sockaddr *)&a, &len);
  if (c == INVALID_SOCKET) return false;
  u_long nb = 1;
  ioctlsocket(c, FIONBIO, &nb);
  BOOL on = TRUE;
  setsockopt(c, IPPROTO_TCP, TCP_NODELAY, (const char *)&on, sizeof on);
  out.Close();
  out.fd_ = (intptr_t)c;
  out.peer_addr_ = ntohl(a.sin_addr.s_addr);
  out.peer_port_ = ntohs(a.sin_port);
  return true;
}

void TcpListener::Close() { CloseFd(fd_); }

// ---- UdpSocket

bool UdpSocket::Open(uint32_t addr, uint16_t port, bool broadcast, std::string *error) {
  Close();
  EnsureWinsock();
  SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
  if (s == INVALID_SOCKET) {
    SetError(error, "socket");
    return false;
  }
  fd_ = (intptr_t)s;
  if (broadcast) {
    BOOL on = TRUE;
    setsockopt(s, SOL_SOCKET, SO_BROADCAST, (const char *)&on, sizeof on);
  }
  // An ICMP port-unreachable reply does not end later receives.
  BOOL off = FALSE;
  DWORD ret = 0;
  WSAIoctl(s, SIO_UDP_CONNRESET, &off, sizeof off, nullptr, 0, &ret, nullptr, nullptr);
  sockaddr_in a = Addr(addr, port);
  if (bind(s, (sockaddr *)&a, sizeof a) != 0) {
    SetError(error, "bind");
    Close();
    return false;
  }
  port_ = BoundPort(fd_);
  return true;
}

bool UdpSocket::SendTo(uint32_t addr, uint16_t port, const void *data, size_t size) {
  if (fd_ == -1) return false;
  sockaddr_in a = Addr(addr, port);
  int n = sendto(S(fd_), (const char *)data, (int)size, 0, (sockaddr *)&a, sizeof a);
  return n == (int)size;
}

int UdpSocket::RecvFrom(void *buf, size_t size, double timeout_s, uint32_t *from_addr, uint16_t *from_port) {
  if (fd_ == -1) return -1;
  int w = Wait(fd_, false, timeout_s);
  if (w <= 0) return w;
  sockaddr_in a{};
  int len = sizeof a;
  int n = recvfrom(S(fd_), (char *)buf, (int)size, 0, (sockaddr *)&a, &len);
  if (n < 0) {
    int e = WSAGetLastError();
    if (e == WSAEMSGSIZE) n = (int)size;
    else return e == WSAEWOULDBLOCK || e == WSAECONNRESET ? 0 : -1;
  }
  if (n == 0) return 0;
  if (from_addr) *from_addr = ntohl(a.sin_addr.s_addr);
  if (from_port) *from_port = ntohs(a.sin_port);
  return n;
}

void UdpSocket::Close() { CloseFd(fd_); }

}  // namespace platform
}  // namespace lhsync
