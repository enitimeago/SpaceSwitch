// Helpers of the service tests: temp folders, endpoint names, a control client, the scan for private text.
#pragma once
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <map>
#include <random>
#include <string>
#include <vector>

#include "core/util/files.h"
#include "core/util/json.h"
#include "core/util/strings.h"
#include "platform/clock.h"
#include "platform/endpoint.h"
#include "platform/process.h"

namespace lhsync {
namespace service_test {

namespace fs = std::filesystem;

// The made-up serials of the tests.
constexpr const char *kHeadsetSerial = "1WMHH000000001";
constexpr const char *kHeadsetSerial2 = "1WMHH000000002";

inline fs::path TestRoot() { return fs::temp_directory_path() / "lhsync_service_test"; }

// An empty folder <temp>/lhsync_service_test/<name>.
inline std::string TempDir(const std::string &name) {
  fs::path dir = TestRoot() / name;
  std::error_code ec;
  fs::remove_all(dir, ec);
  fs::create_directories(dir);
  return dir.string();
}

inline std::string Endpoint(const std::string &name) {
  std::random_device rd;
  return "lhsync-test-" + std::to_string((long long)platform::CurrentPid()) + "-" + name + "-" +
         std::to_string(rd() % 1000000u);
}

inline std::string EnvOr(const char *name, const std::string &def) {
  const char *v = getenv(name);
  return v && *v ? std::string(v) : def;
}

// Text no file of a test folder may hold: the made-up serials, the home folder path, the account name.
inline std::vector<std::string> PrivateNeedles() {
  std::vector<std::string> n = {kHeadsetSerial, kHeadsetSerial2, "LHB-0000000", "LHR-0000000", "OHDG-"};
  std::string home = EnvOr("USERPROFILE", EnvOr("HOME", ""));
  if (home.size() > 3) {
    n.push_back(home);
    std::string fwd = home;
    for (char &c : fwd)
      if (c == '\\') c = '/';
    n.push_back(fwd);
  }
  std::string user = EnvOr("USERNAME", EnvOr("USER", ""));
  if (user.size() >= 3) n.push_back(user);
  return n;
}

// "<file>: <needle>" for every file under dir that holds a needle.
inline std::vector<std::string> FilesHolding(const std::string &dir, const std::vector<std::string> &needles) {
  std::vector<std::string> out;
  std::error_code ec;
  for (auto &e : fs::recursive_directory_iterator(dir, ec)) {
    if (!e.is_regular_file()) continue;
    std::string text;
    if (!ReadFile(e.path().string(), text)) continue;
    for (const std::string &n : needles)
      if (text.find(n) != std::string::npos) out.push_back(e.path().filename().string() + ": " + n);
  }
  return out;
}

// A control client that keeps the last hello, the last status, every event and every reply.
class Client {
 public:
  bool Connect(const std::string &endpoint, double timeout_s = 5) {
    double until = platform::MonotonicSeconds() + timeout_s;
    while (platform::MonotonicSeconds() < until)
      if (c_.Connect(endpoint, 0.5)) return true;
    return false;
  }
  void Close() { c_.Close(); }
  // Reads lines for up to s seconds. false once the connection is closed.
  bool Pump(double s) {
    double until = platform::MonotonicSeconds() + s;
    do {
      std::string line;
      int r = c_.ReadLine(line, 0.02);
      if (r < 0) {
        closed = true;
        return false;
      }
      if (r == 0) continue;
      JVal v;
      if (!JParse(line, v) || v.t != JVal::Obj) continue;
      const JVal *t = v.get("type");
      std::string type = t ? t->s : "";
      if (type == "hello") hello = v;
      else if (type == "status") {
        status = v;
        statuses++;
      } else if (type == "event") {
        events.push_back(v);
      } else if (type == "reply") {
        replies[(int64_t)v.get("id")->num()] = v;
      }
    } while (platform::MonotonicSeconds() < until);
    return true;
  }
  bool WaitFor(const std::function<bool()> &pred, double timeout_s) {
    double until = platform::MonotonicSeconds() + timeout_s;
    while (platform::MonotonicSeconds() < until) {
      if (pred()) return true;
      if (!Pump(0.05)) return pred();
    }
    return pred();
  }
  std::string State() const {
    const JVal *s = status.get("state");
    return s ? s->s : "";
  }
  bool WaitState(const std::string &state, double timeout_s) {
    return WaitFor([&] { return State() == state; }, timeout_s);
  }
  bool HasEvent(const std::string &code) const {
    for (const JVal &e : events)
      if (e.get("code") && e.get("code")->s == code) return true;
    return false;
  }
  const JVal *Event(const std::string &code) const {
    for (const JVal &e : events)
      if (e.get("code") && e.get("code")->s == code) return &e;
    return nullptr;
  }
  // Sends {"type":"command","id":N,"cmd":cmd[,members]} and waits for its reply; Null JVal on timeout.
  JVal Command(const std::string &cmd, const std::string &members = "", double timeout_s = 10) {
    int64_t id = ++next_id_;
    std::string line = "{\"type\":\"command\",\"id\":" + std::to_string(id) + ",\"cmd\":" + JQuote(cmd);
    if (!members.empty()) line += "," + members;
    line += "}";
    if (!c_.SendLine(line, 2)) return JVal();
    WaitFor([&] { return replies.count(id) > 0; }, timeout_s);
    auto it = replies.find(id);
    return it == replies.end() ? JVal() : it->second;
  }
  bool SendRaw(const std::string &line) { return c_.SendLine(line, 2); }
  platform::EndpointClient &raw() { return c_; }

  JVal hello, status;
  std::vector<JVal> events;
  std::map<int64_t, JVal> replies;
  int statuses = 0;
  bool closed = false;

 private:
  platform::EndpointClient c_;
  int64_t next_id_ = 0;
};

inline bool ReplyOk(const JVal &r) {
  const JVal *ok = r.get("ok");
  return ok && ok->t == JVal::Bool && ok->b;
}

}  // namespace service_test
}  // namespace lhsync
