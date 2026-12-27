#include "service/control_server.h"

namespace lhsync {

namespace {

constexpr size_t kMaxClients = 4;
constexpr size_t kMaxQueuedBytes = 1u << 20;  // 1 MiB queued for a client disconnects it
constexpr size_t kMaxQueuedCommands = 256;

}  // namespace

ControlServer::ControlServer() : server_(kMaxClients, kMaxQueuedBytes) {}

ControlServer::~ControlServer() { Stop(); }

bool ControlServer::Start(const std::string &name, const std::string &hello_json, bool *in_use, std::string *error) {
  {
    std::lock_guard<std::mutex> g(m_);
    hello_ = hello_json;
  }
  running_ = server_.Start(name, this, in_use, error);
  return running_;
}

void ControlServer::Stop() {
  if (!running_) return;
  server_.Stop();
  running_ = false;
}

void ControlServer::Broadcast(const std::string &json) {
  if (running_) server_.Broadcast(json);
}

void ControlServer::Reply(platform::EndpointServer::ClientId client, int64_t id, bool ok, const std::string &error) {
  if (!running_) return;
  JsonWriter w;
  w.BeginObject().Key("type").Str("reply").Key("id").Int(id).Key("ok").Bool(ok).Key("error").Str(error).EndObject();
  server_.Send(client, w.str());
}

std::vector<ControlCommand> ControlServer::TakeCommands() {
  std::lock_guard<std::mutex> g(m_);
  std::vector<ControlCommand> out(queue_.begin(), queue_.end());
  queue_.clear();
  return out;
}

void ControlServer::OnConnect(platform::EndpointServer::ClientId id) {
  std::string hello;
  {
    std::lock_guard<std::mutex> g(m_);
    hello = hello_;
  }
  server_.Send(id, hello);
}

void ControlServer::OnLine(platform::EndpointServer::ClientId id, const std::string &line) {
  JVal v;
  if (!JParse(line, v) || v.t != JVal::Obj) return;
  const JVal *type = v.get("type");
  if (!type || type->t != JVal::Str || type->s != "command") return;
  ControlCommand c;
  c.client = id;
  if (const JVal *n = v.get("id")) c.id = (int64_t)n->num(0);
  if (const JVal *cmd = v.get("cmd")) c.cmd = cmd->t == JVal::Str ? cmd->s : std::string();
  c.msg = std::move(v);
  std::lock_guard<std::mutex> g(m_);
  if (queue_.size() < kMaxQueuedCommands) queue_.push_back(std::move(c));
}

}  // namespace lhsync
