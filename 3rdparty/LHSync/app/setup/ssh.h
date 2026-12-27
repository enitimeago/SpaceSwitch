// ssh_script install: the scp and ssh command lines and the console window that runs them.
#pragma once
#include <string>
#include <vector>

namespace lhsync {
namespace setup {

// A relay key file that goes to the headset with the install; both members empty: none.
struct SshRelayKey {
  std::string file;    // path of the PC's relay key file
  std::string option;  // option of the install script that takes the file's path on the headset
};

// user@address text: exactly one '@', a non-empty user and address, no leading '-', and only letters, digits and .
bool ValidSshTarget(const std::string &target);
// File name of a manifest's install.file: letters, digits, . _ -; no leading '-' or '.'.
bool ValidFileName(const std::string &name);
// Relative script path of a manifest's install.script: letters, digits, . _ - /; no "..", no leading '/' or '-'.
bool ValidScriptPath(const std::string &path);
// Both members empty, or: a file path without the characters " % $ ` and without control characters (on Linux also
// without a backslash) whose name is a file name (ValidFileName), and an option of "--", then lower-case letters,
// digits and '-'.
bool ValidRelayKey(const SshRelayKey &key);
// The name of a path: the text after its last slash or backslash.
std::string FileNameOf(const std::string &path);

// scp arguments: <file> [<key file>] <target>:/tmp/
std::vector<std::string> ScpArgs(const std::string &file, const std::string &target,
                                 const std::string &key_file = std::string());
// Command run on the headset: cd /tmp && tar -xzf <file> && cd <script folder> && sh ./<script name>. With a key:
// (<that command> <option> /tmp/<key file name>); rm -f /tmp/<key file name>
std::string RemoteCommand(const std::string &file, const std::string &script, const SshRelayKey &key = SshRelayKey());
// ssh arguments: -t <target> <remote command>
std::vector<std::string> SshArgs(const std::string &target, const std::string &remote);

// Console script: scp "<file>" ["<key file>"] "<target>:/tmp/" && ssh "-t" "<target>" "<remote command>". Empty when
// an input is not valid.
std::string ConsoleScript(const std::string &file, const std::string &script, const std::string &target,
                          const SshRelayKey &key = SshRelayKey());

// Opens the console window in parts_dir (the folder that holds file). false: *error holds the reason.
bool StartSshConsole(const std::string &parts_dir, const std::string &file, const std::string &script,
                     const std::string &target, const SshRelayKey &key, std::string *error);

}  // namespace setup
}  // namespace lhsync
