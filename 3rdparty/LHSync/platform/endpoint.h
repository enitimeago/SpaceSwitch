// Control endpoint: a local stream of text lines between one server and up to N clients of the same user.
#pragma once
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>

namespace lhsync {
namespace platform {

constexpr size_t kMaxLineBytes = 1 << 20;  // 1 MiB

// Endpoint name of the service for the current user: "LHSync" (Windows), "lhsync-<uid>" (Linux).
std::string ControlEndpointName();

enum class EndpointDrop {
  kClosed,   // the client closed the connection, or a read or write failed
  kBehind,   // more than max_queued_bytes queued for the client
  kLineTooLong,
  kByServer,  // EndpointServer::Disconnect
  kStopped,   // EndpointServer::Stop
};

class EndpointServer {
 public:
  using ClientId = uint64_t;  // 1, 2, 3, ... in connection order; never reused within one server

  // Called on the server's I/O thread. The handler may call Send, Broadcast and Disconnect from inside a callback.
  struct Handler {
    virtual ~Handler() = default;
    virtual void OnConnect(ClientId) {}
    virtual void OnLine(ClientId, const std::string &line) = 0;
    virtual void OnDisconnect(ClientId, EndpointDrop) {}
  };

  // max_clients: connections beyond it are closed at accept.
  explicit EndpointServer(size_t max_clients = 4, size_t max_queued_bytes = 1 << 20);
  ~EndpointServer();  // Stop()
  EndpointServer(const EndpointServer &) = delete;
  EndpointServer &operator=(const EndpointServer &) = delete;

  // Creates the endpoint and starts the I/O thread.
  bool Start(const std::string &name, Handler *handler, bool *in_use = nullptr, std::string *error = nullptr);
  // Disconnects every client (OnDisconnect kStopped), closes the endpoint and joins the I/O thread.
  void Stop();

  // Queues line + '\n' for the client. false when the client is unknown or was disconnected for being behind.
  bool Send(ClientId id, const std::string &line);
  // Queues line + '\n' for every client.
  void Broadcast(const std::string &line);
  void Disconnect(ClientId id);

  size_t client_count() const;
  uint64_t refused_count() const;  // connections closed at accept: over max_clients, or another uid (Linux)

  struct Impl;

 private:
  std::unique_ptr<Impl> impl_;
};

class EndpointClient {
 public:
  EndpointClient();
  ~EndpointClient();
  EndpointClient(const EndpointClient &) = delete;
  EndpointClient &operator=(const EndpointClient &) = delete;

  // Connects to the server of the name within timeout_s. false: no server, or busy past the timeout.
  bool Connect(const std::string &name, double timeout_s, std::string *error = nullptr);
  // Writes line + '\n' within timeout_s. false on timeout, close or error.
  bool SendLine(const std::string &line, double timeout_s);
  // 1: line holds the next line. 0: timeout. -1: closed or error.
  int ReadLine(std::string &line, double timeout_s);
  void Close();
  bool is_connected() const;

  struct Impl;

 private:
  std::unique_ptr<Impl> impl_;
};

}  // namespace platform
}  // namespace lhsync
