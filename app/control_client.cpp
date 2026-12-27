#include "app/control_client.h"

#include <utility>
#include <vector>

#include "core/util/json.h"
#include "platform/clock.h"
#include "platform/endpoint.h"

namespace lhsync {

namespace {

const JVal *Field(const JVal &v, const char *k, JVal::Type t) {
  const JVal *c = v.get(k);
  return (c && c->t == t) ? c : nullptr;
}

}  // namespace

std::string CommandFailedEvent(double t, const std::string &cmd, const std::string &error) {
  JsonWriter w;
  w.BeginObject().Key("type").Str("event").Key("t").Num(t).Key("code").Str("command.failed");
  w.Key("text").Str("command.failed cmd=" + cmd + " error=" + error);
  w.Key("fields").BeginObject().Key("cmd").Str(cmd).Key("error").Str(error).EndObject();
  w.EndObject();
  return w.str();
}

ControlClient::ControlClient(Options options) : opt_(std::move(options)) {}

ControlClient::~ControlClient() { Stop(); }

void ControlClient::Start() {
  if (thread_.joinable()) return;
  stop_ = false;
  thread_ = std::thread([this] { Run(); });
}

void ControlClient::Stop() {
  stop_ = true;
  if (thread_.joinable()) thread_.join();
  connected_ = false;
}

ControlClient::Stats ControlClient::stats() const {
  std::lock_guard<std::mutex> lock(mu_);
  return stats_;
}

int ControlClient::Send(const pages::Command &c) {
  if (!pages::IsServiceCommand(c)) return 0;
  int id = next_id_++;
  std::string line = pages::ServiceCommandJson(c, id);
  std::string name;
  JVal v;
  if (JParse(line, v))
    if (const JVal *n = Field(v, "cmd", JVal::Str)) name = n->s;
  std::lock_guard<std::mutex> lock(mu_);
  out_.push_back(line);
  pending_[id] = name;
  return id;
}

void ControlClient::Push(std::string line) {
  double now = platform::MonotonicSeconds();
  std::lock_guard<std::mutex> lock(mu_);
  last_line_s_ = now;
  if (line.size() > opt_.max_line_bytes) {
    stats_.dropped_long++;
    return;
  }
  JVal v;
  if (!JParse(line, v) || v.t != JVal::Obj) {
    stats_.dropped_invalid++;
    return;
  }
  const JVal *type = Field(v, "type", JVal::Str);
  if (type && type->s == "reply") {
    const JVal *id = Field(v, "id", JVal::Num);
    const JVal *ok = Field(v, "ok", JVal::Bool);
    std::string cmd;
    if (id) {
      auto it = pending_.find((int)id->n);
      if (it != pending_.end()) {
        cmd = it->second;
        pending_.erase(it);
      }
    }
    if (ok && !ok->b) {
      const JVal *err = Field(v, "error", JVal::Str);
      in_.push_back(CommandFailedEvent(last_t_, cmd, err ? err->s : std::string()));
    }
    return;
  }
  if (const JVal *t = Field(v, "t", JVal::Num)) last_t_ = t->n;
  in_.push_back(std::move(line));
}

void ControlClient::Run() {
  platform::EndpointClient client;
  while (!stop_) {
    if (!client.is_connected()) {
      if (connected_) {
        connected_ = false;
        std::lock_guard<std::mutex> lock(mu_);
        stats_.disconnects++;
        out_.clear();
        pending_.clear();
      }
      double t0 = platform::MonotonicSeconds();
      client.Close();
      if (client.Connect(opt_.endpoint, 0.2)) {
        std::lock_guard<std::mutex> lock(mu_);
        stats_.connects++;
        out_.clear();
        connected_ = true;
        continue;
      }
      while (!stop_ && platform::MonotonicSeconds() - t0 < opt_.retry_s) platform::SleepMs(20);
      continue;
    }
    std::vector<std::string> lines;
    {
      std::lock_guard<std::mutex> lock(mu_);
      lines.assign(out_.begin(), out_.end());
      out_.clear();
    }
    bool failed = false;
    for (const std::string &l : lines) {
      if (!client.SendLine(l, 1.0)) {
        failed = true;
        break;
      }
      std::lock_guard<std::mutex> lock(mu_);
      stats_.sent++;
    }
    if (failed) {
      client.Close();
      continue;
    }
    std::string line;
    int r = client.ReadLine(line, 0.05);
    if (r == 1) {
      Push(std::move(line));
      // Lines already buffered are taken without waiting.
      while (!stop_ && client.ReadLine(line, 0) == 1) Push(std::move(line));
    } else if (r < 0) {
      client.Close();
    }
  }
  client.Close();
}

bool ControlClient::Poll(pages::PageModel &m) {
  std::deque<std::string> lines;
  double last = -1;
  bool conn = connected_.load();
  {
    std::lock_guard<std::mutex> lock(mu_);
    lines.swap(in_);
    last = last_line_s_;
    stats_.lines += lines.size();
    if (conn && !was_connected_) last_line_s_ = last = platform::MonotonicSeconds();
    was_connected_ = conn;
  }
  bool changed = false;
  for (const std::string &l : lines) changed |= m.ApplyMessage(l);
  double now = platform::MonotonicSeconds();
  bool silent = !conn || last < 0 || now - last > opt_.silence_s;
  if (silent != m.not_responding) {
    m.not_responding = silent;
    changed = true;
  }
  return changed;
}

}  // namespace lhsync
