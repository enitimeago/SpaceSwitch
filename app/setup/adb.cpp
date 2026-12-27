#include "app/setup/adb.h"

#include <cstdlib>
#include <utility>

#include "core/util/strings.h"
#include "platform/net.h"

namespace lhsync {
namespace setup {

namespace {

std::vector<std::string> Words(const std::string &line) {
  std::vector<std::string> out;
  std::string cur;
  for (char ch : line) {
    if (ch == ' ' || ch == '\t') {
      if (!cur.empty()) out.push_back(cur);
      cur.clear();
    } else {
      cur += ch;
    }
  }
  if (!cur.empty()) out.push_back(cur);
  return out;
}

int Hex4(const std::string &s, size_t at) {
  if (s.size() < at + 4) return -1;
  int v = 0;
  for (size_t i = at; i < at + 4; i++) {
    char ch = s[i];
    int d = ch >= '0' && ch <= '9' ? ch - '0' : ch >= 'a' && ch <= 'f' ? ch - 'a' + 10 : ch >= 'A' && ch <= 'F' ? ch - 'A' + 10 : -1;
    if (d < 0) return -1;
    v = v * 16 + d;
  }
  return v;
}

}  // namespace

std::vector<AdbDeviceLine> ParseDevices(const std::string &output) {
  std::vector<AdbDeviceLine> out;
  bool listing = false;
  for (const std::string &raw : Split(output, '\n')) {
    std::string line = Trim(raw);
    if (line.empty()) continue;
    if (StartsWith(line, "List of devices")) {
      listing = true;
      continue;
    }
    if (!listing || line[0] == '*') continue;
    std::vector<std::string> w = Words(line);
    if (w.size() < 2) continue;
    AdbDeviceLine d;
    d.serial = w[0];
    d.state = w[1];
    for (size_t i = 2; i < w.size(); i++) {
      if (StartsWith(w[i], "device:")) d.device = w[i].substr(7);
      else if (StartsWith(w[i], "model:")) d.model = w[i].substr(6);
    }
    // "no permissions (...)" and other multi-word states.
    if (d.state == "no") d.state = "no_permissions";
    out.push_back(d);
  }
  return out;
}

std::vector<AdbMdnsService> ParseMdnsServices(const std::string &output) {
  std::vector<AdbMdnsService> out;
  for (const std::string &raw : Split(output, '\n')) {
    std::string line = Trim(raw);
    if (line.empty() || line[0] == '*' || StartsWith(line, "List of")) continue;
    std::vector<std::string> w = Words(line);
    if (w.size() < 3 || w[2].find(':') == std::string::npos) continue;
    AdbMdnsService s;
    s.instance = w[0];
    s.type = w[1];
    if (!s.type.empty() && s.type.back() == '.') s.type.pop_back();
    s.address = w[2];
    out.push_back(s);
  }
  return out;
}

std::string ParseGetprop(const std::string &output) {
  for (const std::string &l : Split(output, '\n')) {
    std::string t = Trim(l);
    if (!t.empty()) return t;
  }
  return std::string();
}

bool RootGranted(const std::string &output) { return output.find("uid=0") != std::string::npos; }

int ParseClientVersion(const std::string &output) {
  const std::string key = "Android Debug Bridge version ";
  size_t p = output.find(key);
  if (p == std::string::npos) return 0;
  std::string v = output.substr(p + key.size());
  size_t e = v.find_first_of(" \r\n");
  std::vector<std::string> parts = Split(v.substr(0, e), '.');
  if (parts.size() != 3) return 0;
  return atoi(parts[2].c_str());
}

int ParseServerVersion(const std::string &reply) {
  if (reply.compare(0, 4, "OKAY") != 0) return 0;
  int len = Hex4(reply, 4);
  if (len != 4) return 0;
  int v = Hex4(reply, 8);
  return v < 0 ? 0 : v;
}

std::string LastLine(const std::string &output) {
  std::vector<std::string> lines = Split(output, '\n');
  for (size_t i = lines.size(); i-- > 0;) {
    std::string t = Trim(lines[i]);
    if (!t.empty()) return t;
  }
  return std::string();
}

Adb::Adb(Options options) : opt_(std::move(options)) {}

platform::RunResult Adb::Run(const std::vector<std::string> &args, double timeout_s) const {
  double t = timeout_s < 0 ? opt_.timeout_s : timeout_s;
  if (opt_.run) return opt_.run(opt_.exe, args, t);
  return platform::RunProcess(opt_.exe, args, t);
}

platform::RunResult Adb::Shell(const std::string &serial, const std::string &command, double timeout_s) const {
  return Run({"-s", serial, "shell", command}, timeout_s);
}

int Adb::QueryServerVersion(double timeout_s) const {
  platform::TcpStream s;
  if (!s.Connect(platform::kIpv4Loopback, opt_.server_port, timeout_s)) return 0;
  const std::string req = "host:version";
  std::string msg = Fmt("%04X", (unsigned)req.size()) + req;
  if (!s.WriteAll(msg, timeout_s)) return 0;
  std::string reply;
  char buf[64];
  while (reply.size() < 12) {
    int n = s.Read(buf, sizeof buf, timeout_s);
    if (n <= 0) break;
    reply.append(buf, (size_t)n);
  }
  return ParseServerVersion(reply);
}

int Adb::ClientVersion() const {
  platform::RunResult r = Run({"version"}, 10);
  return r.exit_code == 0 ? ParseClientVersion(r.output) : 0;
}

}  // namespace setup
}  // namespace lhsync
