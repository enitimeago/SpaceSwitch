#include "app/host_facts.h"

#include "core/util/files.h"
#include "core/util/json.h"
#include "core/util/strings.h"
#include "platform/paths.h"
#include "platform/process.h"

namespace lhsync {

namespace {
#ifdef _WIN32
const char kServer[] = "vrserver.exe";
#else
const char kServer[] = "vrserver";
#endif
}  // namespace

bool DriverOffInSettings(const std::string &vrsettings_text) {
  JVal v;
  if (!JParse(vrsettings_text, v) || v.t != JVal::Obj) return false;
  const JVal *d = v.get("driver_lhsync");
  if (!d || d->t != JVal::Obj) return false;
  const JVal *enable = d->get("enable"), *blocked = d->get("blocked_by_safe_mode");
  return (enable && enable->t == JVal::Bool && !enable->b) || (blocked && blocked->t == JVal::Bool && blocked->b);
}

std::string NoServiceReason() {
  if (!platform::ProcessRunning(kServer)) return "host_off";
  std::string dir = platform::SteamVrConfigDir(), text;
  if (!dir.empty() && ReadFile(JoinPath(dir, "steamvr.vrsettings"), text) && DriverOffInSettings(text))
    return "driver_off";
  return std::string();
}

}  // namespace lhsync
