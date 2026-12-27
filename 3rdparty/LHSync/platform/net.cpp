// Destructors and move operations of the socket classes; the rest is in platform/win/net.cpp and
// platform/linux/net.cpp.
#include "platform/net.h"

namespace lhsync {
namespace platform {

TcpStream::~TcpStream() { Close(); }

TcpStream::TcpStream(TcpStream &&o) noexcept : fd_(o.fd_), peer_addr_(o.peer_addr_), peer_port_(o.peer_port_) {
  o.fd_ = -1;
}

TcpStream &TcpStream::operator=(TcpStream &&o) noexcept {
  if (this != &o) {
    Close();
    fd_ = o.fd_;
    peer_addr_ = o.peer_addr_;
    peer_port_ = o.peer_port_;
    o.fd_ = -1;
  }
  return *this;
}

TcpListener::~TcpListener() { Close(); }

TcpListener::TcpListener(TcpListener &&o) noexcept : fd_(o.fd_), port_(o.port_) { o.fd_ = -1; }

TcpListener &TcpListener::operator=(TcpListener &&o) noexcept {
  if (this != &o) {
    Close();
    fd_ = o.fd_;
    port_ = o.port_;
    o.fd_ = -1;
  }
  return *this;
}

UdpSocket::~UdpSocket() { Close(); }

UdpSocket::UdpSocket(UdpSocket &&o) noexcept : fd_(o.fd_), port_(o.port_) { o.fd_ = -1; }

UdpSocket &UdpSocket::operator=(UdpSocket &&o) noexcept {
  if (this != &o) {
    Close();
    fd_ = o.fd_;
    port_ = o.port_;
    o.fd_ = -1;
  }
  return *this;
}

}  // namespace platform
}  // namespace lhsync
