// Control server: control protocol 1 (newline-delimited JSON) over platform::EndpointServer.
#pragma once
#include <atomic>
#include <deque>
#include <mutex>
#include <string>
#include <vector>

#include "core/util/json.h"
#include "platform/endpoint.h"

namespace lhsync {

struct ControlCommand {
  platform::EndpointServer::ClientId client = 0;
  int64_t id = 0;   // the command's id; 0 when absent
  std::string cmd;  // "pause", "realign", ...; "" when the line is no command
  JVal msg;         // the whole message
};

class ControlServer : private platform::EndpointServer::Handler {
 public:
  ControlServer();
  ~ControlServer() override;
  ControlServer(const ControlServer &) = delete;
  ControlServer &operator=(const ControlServer &) = delete;

  // false: *in_use when another server holds the name, else *error holds the reason.
  bool Start(const std::string &name, const std::string &hello_json, bool *in_use, std::string *error);
  void Stop();
  bool running() const { return running_; }

  // One message to every client.
  void Broadcast(const std::string &json);
  // {"type":"reply","id":id,"ok":ok,"error":error} to one client.
  void Reply(platform::EndpointServer::ClientId client, int64_t id, bool ok, const std::string &error);
  // The commands received since the last call, in arrival order.
  std::vector<ControlCommand> TakeCommands();

  size_t client_count() const { return server_.client_count(); }

 private:
  platform::EndpointServer server_;
  std::atomic<bool> running_{false};
  std::mutex m_;
  std::string hello_;
  std::deque<ControlCommand> queue_;

  void OnConnect(platform::EndpointServer::ClientId id) override;
  void OnLine(platform::EndpointServer::ClientId id, const std::string &line) override;
};

}  // namespace lhsync
