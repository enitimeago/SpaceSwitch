// fake_adb: a stand-in for the adb program in tests.
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

namespace {

bool Match(const char *p, const char *s) {
  if (*p == '\0') return *s == '\0';
  if (*p == '*') {
    for (const char *t = s;; t++) {
      if (Match(p + 1, t)) return true;
      if (*t == '\0') return false;
    }
  }
  return *p == *s && Match(p + 1, s + 1);
}

std::string Unescape(const std::string &s) {
  std::string out;
  for (size_t i = 0; i < s.size(); i++) {
    if (s[i] == '\\' && i + 1 < s.size()) {
      char c = s[i + 1];
      if (c == 'n') { out += '\n'; i++; continue; }
      if (c == 't') { out += '\t'; i++; continue; }
      if (c == '\\') { out += '\\'; i++; continue; }
    }
    out += s[i];
  }
  return out;
}

std::vector<std::string> Fields(const std::string &line) {
  std::vector<std::string> f;
  size_t start = 0;
  for (int i = 0; i < 3; i++) {
    size_t tab = line.find('\t', start);
    if (tab == std::string::npos) break;
    f.push_back(line.substr(start, tab - start));
    start = tab + 1;
  }
  f.push_back(line.substr(start));
  return f;
}

}  // namespace

int main(int argc, char **argv) {
  std::string cmd;
  for (int i = 1; i < argc; i++) {
    if (i > 1) cmd += ' ';
    cmd += argv[i];
  }
  if (const char *log = std::getenv("FAKE_ADB_LOG")) {
    std::ofstream f(log, std::ios::app | std::ios::binary);
    f << cmd << "\n";
  }
  const char *script = std::getenv("FAKE_ADB_SCRIPT");
  if (!script) return 1;
  std::ifstream in(script, std::ios::binary);
  std::string line;
  while (std::getline(in, line)) {
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (line.empty() || line[0] == '#') continue;
    std::vector<std::string> f = Fields(line);
    if (f.size() != 4) continue;
    if (!Match(f[0].c_str(), cmd.c_str())) continue;
    int delay = std::atoi(f[2].c_str());
    if (delay > 0) std::this_thread::sleep_for(std::chrono::milliseconds(delay));
    std::string out = Unescape(f[3]);
    std::fwrite(out.data(), 1, out.size(), stdout);
    std::fflush(stdout);
    return std::atoi(f[1].c_str());
  }
  return 1;
}
