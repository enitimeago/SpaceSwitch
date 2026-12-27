#include "app/setup/ssh.h"

#include "platform/run.h"

namespace lhsync {
namespace setup {

namespace {

bool Alnum(char ch) { return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9'); }

// Each argument in double quotes; the arguments hold no quote (validated before).
std::string Join(const std::string &program, const std::vector<std::string> &args) {
  std::string s = program;
  for (const std::string &a : args) s += " \"" + a + "\"";
  return s;
}

}  // namespace

bool ValidSshTarget(const std::string &target) {
  size_t at = target.find('@');
  if (at == std::string::npos || at == 0 || at + 1 >= target.size()) return false;
  if (target.find('@', at + 1) != std::string::npos) return false;
  if (target[0] == '-' || target[at + 1] == '-') return false;
  for (char ch : target)
    if (!(Alnum(ch) || ch == '.' || ch == '_' || ch == '-' || ch == ':' || ch == '[' || ch == ']' || ch == '@'))
      return false;
  return true;
}

bool ValidFileName(const std::string &name) {
  if (name.empty() || name[0] == '-' || name[0] == '.') return false;
  for (char ch : name)
    if (!(Alnum(ch) || ch == '.' || ch == '_' || ch == '-')) return false;
  return true;
}

bool ValidScriptPath(const std::string &path) {
  if (path.empty() || path[0] == '/' || path[0] == '-' || path.find("..") != std::string::npos) return false;
  if (path.back() == '/') return false;
  for (char ch : path)
    if (!(Alnum(ch) || ch == '.' || ch == '_' || ch == '-' || ch == '/')) return false;
  return true;
}

std::string FileNameOf(const std::string &path) {
  size_t slash = path.find_last_of("/\\");
  return slash == std::string::npos ? path : path.substr(slash + 1);
}

bool ValidRelayKey(const SshRelayKey &key) {
  if (key.file.empty() && key.option.empty()) return true;
  if (key.file.empty() || key.option.size() < 3 || key.option[0] != '-' || key.option[1] != '-') return false;
  for (size_t i = 2; i < key.option.size(); i++) {
    char ch = key.option[i];
    if (!((ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '-')) return false;
  }
  for (char ch : key.file) {
    if ((unsigned char)ch < 32 || ch == '"' || ch == '%' || ch == '$' || ch == '`') return false;
#ifndef _WIN32
    if (ch == '\\') return false;
#endif
  }
  return ValidFileName(FileNameOf(key.file));
}

std::vector<std::string> ScpArgs(const std::string &file, const std::string &target, const std::string &key_file) {
  std::vector<std::string> args = {file};
  if (!key_file.empty()) args.push_back(key_file);
  args.push_back(target + ":/tmp/");
  return args;
}

std::string RemoteCommand(const std::string &file, const std::string &script, const SshRelayKey &key) {
  size_t slash = script.rfind('/');
  std::string cmd = "cd /tmp && tar -xzf " + file;
  if (slash != std::string::npos) cmd += " && cd " + script.substr(0, slash);
  cmd += " && sh ./" + (slash == std::string::npos ? script : script.substr(slash + 1));
  if (key.file.empty()) return cmd;
  std::string remote = "/tmp/" + FileNameOf(key.file);
  return "(" + cmd + " " + key.option + " " + remote + "); rm -f " + remote;
}

std::vector<std::string> SshArgs(const std::string &target, const std::string &remote) {
  return {"-t", target, remote};
}

std::string ConsoleScript(const std::string &file, const std::string &script, const std::string &target,
                          const SshRelayKey &key) {
  if (!ValidSshTarget(target) || !ValidFileName(file) || !ValidScriptPath(script) || !ValidRelayKey(key))
    return std::string();
  std::string scp = Join("scp", ScpArgs(file, target, key.file));
  std::string ssh = Join("ssh", SshArgs(target, RemoteCommand(file, script, key)));
  return scp + " && " + ssh;
}

bool StartSshConsole(const std::string &parts_dir, const std::string &file, const std::string &script,
                     const std::string &target, const SshRelayKey &key, std::string *error) {
  std::string s = ConsoleScript(file, script, target, key);
  if (s.empty()) {
    if (error) *error = "invalid input";
    return false;
  }
  return platform::StartConsoleScript(s, parts_dir, error);
}

}  // namespace setup
}  // namespace lhsync
