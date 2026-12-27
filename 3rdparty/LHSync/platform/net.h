// IPv4 sockets: TCP client and listener, UDP with broadcast, the local interface list, address text.
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace lhsync {
namespace platform {

constexpr uint32_t kIpv4Any = 0;                  // 0.0.0.0
constexpr uint32_t kIpv4Loopback = 0x7F000001u;   // 127.0.0.1
constexpr uint32_t kIpv4Broadcast = 0xFFFFFFFFu;  // 255.255.255.255

// "a.b.c.d"
std::string Ipv4ToString(uint32_t addr);
// Dotted quad only; false for any other text.
bool ParseIpv4(const std::string &text, uint32_t &addr);
// Dotted quad or host name (getaddrinfo, IPv4 only). false when it does not resolve.
bool ResolveIpv4(const std::string &host, uint32_t &addr);

// true for 10/8, 172.16/12, 192.168/16, 169.254/16, 127/8, 0.0.0.0 and 255.255.255.255.
bool IsPrivateIpv4(uint32_t addr);
// Address text for logs and files: the dotted quad for a private, link-local or loopback address, else "<public>".
std::string LogAddress(uint32_t addr);
// As above for text: a dotted quad as above, any other text (a host name) "<host>".
std::string LogAddress(const std::string &text);

struct Ipv4Interface {
  uint32_t address = 0;
  uint32_t netmask = 0;
  uint32_t broadcast = 0;  // directed broadcast address: address | ~netmask
  int prefix_length = 0;   // bits set in netmask
  bool loopback = false;
};

// IPv4 addresses of the interfaces that are up, loopback included.
std::vector<Ipv4Interface> ListIpv4Interfaces();

// Connected TCP stream. Move-only; the destructor closes it.
class TcpStream {
 public:
  TcpStream() = default;
  ~TcpStream();
  TcpStream(TcpStream &&o) noexcept;
  TcpStream &operator=(TcpStream &&o) noexcept;
  TcpStream(const TcpStream &) = delete;
  TcpStream &operator=(const TcpStream &) = delete;

  // Connects within timeout_s. Sets TCP_NODELAY and SO_KEEPALIVE. false: *error holds the reason.
  bool Connect(uint32_t addr, uint16_t port, double timeout_s, std::string *error = nullptr);
  // > 0 bytes, 0 timeout, -1 closed or error.
  int Read(void *buf, size_t size, double timeout_s);
  // Writes all bytes within timeout_s in total. false on timeout, close or error.
  bool WriteAll(const void *data, size_t size, double timeout_s);
  bool WriteAll(const std::string &data, double timeout_s) { return WriteAll(data.data(), data.size(), timeout_s); }
  void Close();
  bool is_open() const { return fd_ != -1; }
  uint32_t peer_address() const { return peer_addr_; }
  uint16_t peer_port() const { return peer_port_; }

 private:
  friend class TcpListener;
  intptr_t fd_ = -1;
  uint32_t peer_addr_ = 0;
  uint16_t peer_port_ = 0;
};

// Listening TCP socket. Move-only; the destructor closes it.
class TcpListener {
 public:
  TcpListener() = default;
  ~TcpListener();
  TcpListener(TcpListener &&o) noexcept;
  TcpListener &operator=(TcpListener &&o) noexcept;
  TcpListener(const TcpListener &) = delete;
  TcpListener &operator=(const TcpListener &) = delete;

  // Binds addr:port (port 0: a free port) with SO_REUSEADDR on Linux, SO_EXCLUSIVEADDRUSE on Windows.
  bool Listen(uint32_t addr, uint16_t port, int backlog = 8, std::string *error = nullptr);
  // true: out holds the new connection. false: timeout or error.
  bool Accept(TcpStream &out, double timeout_s);
  void Close();
  bool is_open() const { return fd_ != -1; }
  uint16_t port() const { return port_; }

 private:
  intptr_t fd_ = -1;
  uint16_t port_ = 0;
};

// UDP socket. Move-only; the destructor closes it.
class UdpSocket {
 public:
  UdpSocket() = default;
  ~UdpSocket();
  UdpSocket(UdpSocket &&o) noexcept;
  UdpSocket &operator=(UdpSocket &&o) noexcept;
  UdpSocket(const UdpSocket &) = delete;
  UdpSocket &operator=(const UdpSocket &) = delete;

  // Binds addr:port (port 0: a free port). broadcast sets SO_BROADCAST.
  bool Open(uint32_t addr, uint16_t port, bool broadcast, std::string *error = nullptr);
  // false when the datagram was not sent.
  bool SendTo(uint32_t addr, uint16_t port, const void *data, size_t size);
  bool SendTo(uint32_t addr, uint16_t port, const std::string &data) {
    return SendTo(addr, port, data.data(), data.size());
  }
  // > 0 bytes of one datagram (truncated to size), 0 timeout, -1 error. from_addr and from_port may be null.
  int RecvFrom(void *buf, size_t size, double timeout_s, uint32_t *from_addr, uint16_t *from_port);
  void Close();
  bool is_open() const { return fd_ != -1; }
  uint16_t port() const { return port_; }

 private:
  intptr_t fd_ = -1;
  uint16_t port_ = 0;
};

}  // namespace platform
}  // namespace lhsync
