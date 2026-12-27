// lhsync_fake_host: a Service with a FakeHost driven by a script, on loopback.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include "core/util/files.h"
#include "platform/clock.h"
#include "platform/process.h"
#include "service/service.h"
#include "tools/fake_host/fake_host.h"

using namespace lhsync;

int main(int argc, char **argv) {
  std::string script_path, data_dir, endpoint, target = "127.0.0.1";
  double seconds = 60;
  for (int i = 1; i < argc; i++) {
    std::string a = argv[i];
    if (a == "--script" && i + 1 < argc) script_path = argv[++i];
    else if (a == "--data-dir" && i + 1 < argc) data_dir = argv[++i];
    else if (a == "--endpoint" && i + 1 < argc) endpoint = argv[++i];
    else if (a == "--seconds" && i + 1 < argc) seconds = atof(argv[++i]);
    else if (a == "--target" && i + 1 < argc) target = argv[++i];
    else {
      fprintf(stderr,
              "usage: lhsync_fake_host --script <file> --data-dir <folder> [--endpoint <name>] [--seconds <s>]"
              " [--target <addr[:port]>]\n");
      return 2;
    }
  }
  if (script_path.empty() || data_dir.empty()) {
    fprintf(stderr, "--script and --data-dir are required\n");
    return 2;
  }
  std::string text, err;
  if (!ReadFile(script_path, text)) {
    fprintf(stderr, "cannot read %s\n", script_path.c_str());
    return 1;
  }
  fake_host::Script script;
  if (!fake_host::ParseScript(text, &script, &err)) {
    fprintf(stderr, "script: %s\n", err.c_str());
    return 1;
  }
  if (endpoint.empty()) endpoint = "lhsync-fake-host-" + std::to_string((long long)platform::CurrentPid());
  fake_host::FakeHost host(script);
  ServiceOptions opt;
  opt.data_dir = data_dir;
  opt.endpoint_name = endpoint;
  opt.discovery_targets = {target};
  opt.openhouse_room = false;
  opt.builtin_imu = false;
  Service service(host, opt);
  if (!service.Start(&err)) {
    fprintf(stderr, "service: %s\n", err.c_str());
    return 1;
  }
  printf("endpoint %s\n", endpoint.c_str());
  double t0 = platform::MonotonicSeconds();
  while (platform::MonotonicSeconds() - t0 < seconds) {
    platform::SleepMs(1000);
    printf("%6.1f s  start %d/%d  stop %d  start_app %d  apply %zu  first_active %s\n",
           platform::MonotonicSeconds() - t0, host.starts(), host.start_calls(), host.stops(), host.start_apps(),
           host.apply_count(), host.first_active_apply() < 0 ? "-" : "yes");
    fflush(stdout);
  }
  service.Stop();
  return 0;
}
