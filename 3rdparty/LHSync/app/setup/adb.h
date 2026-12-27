// The adb program: command runs, output parsers and the adb server's version query.
#pragma once
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "platform/run.h"

namespace lhsync {
namespace setup {

// One line of "adb devices -l".
struct AdbDeviceLine {
  std::string serial;
  std::string state;     // device, unauthorized, offline, ...
  std::string device;    // value of "device:" (ro.product.device); may be empty
  std::string model;     // value of "model:"
};

// Device lines of "adb devices -l" output.
std::vector<AdbDeviceLine> ParseDevices(const std::string &output);

// One line of "adb mdns services": a device that announces adb on the network.
struct AdbMdnsService {
  std::string instance;
  std::string type;     // _adb._tcp (adb over TCP), _adb-tls-connect._tcp, _adb-tls-pairing._tcp
  std::string address;  // <address>:<port>
};

// Service lines of "adb mdns services" output.
std::vector<AdbMdnsService> ParseMdnsServices(const std::string &output);

// First line of a getprop value, trimmed.
std::string ParseGetprop(const std::string &output);

// true when the output of "su -c id" holds "uid=0".
bool RootGranted(const std::string &output);

// Client version of "adb version" output ("Android Debug Bridge version 1.0.41" -> 41); 0 when absent.
int ParseClientVersion(const std::string &output);

// Server version of a host:version reply ("OKAY" + 4 hex digits length + 4 hex digits version); 0 when malformed.
int ParseServerVersion(const std::string &reply);

// Last non-empty line of a command's output, trimmed.
std::string LastLine(const std::string &output);

// Runs a program: the function form of platform::RunProcess, replaced in tests.
using RunFn = std::function<platform::RunResult(const std::string &exe, const std::vector<std::string> &args,
                                                double timeout_s)>;

class Adb {
 public:
  struct Options {
    std::string exe;                    // adb program
    uint16_t server_port = 5037;        // adb server port on 127.0.0.1
    double timeout_s = 30;              // limit of one command
    RunFn run;                          // empty: platform::RunProcess
  };
  explicit Adb(Options options);

  // adb <args>.
  platform::RunResult Run(const std::vector<std::string> &args, double timeout_s = -1) const;
  // adb -s <serial> shell <command>.
  platform::RunResult Shell(const std::string &serial, const std::string &command, double timeout_s = -1) const;

  // Version of the server listening on 127.0.0.1:server_port (host:version request); 0 when none answers.
  int QueryServerVersion(double timeout_s = 1.0) const;
  // Version of the adb client (adb version); 0 when it does not run.
  int ClientVersion() const;

  const Options &options() const { return opt_; }

 private:
  Options opt_;
};

}  // namespace setup
}  // namespace lhsync
