#include "app/setup/pc_install_linux.h"

#include <signal.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <sstream>
#include <system_error>

#include "core/util/files.h"
#include "core/util/json.h"
#include "core/util/strings.h"
#include "platform/process.h"
#include "platform/run.h"

namespace lhsync {
namespace setup {

namespace fs = std::filesystem;

namespace {

constexpr const char kMonadoName[] = "lhsync-monado";

std::string Env(const char *name) {
  const char *v = std::getenv(name);
  return v ? std::string(v) : std::string();
}

std::string Join(const std::string &a, const std::string &b) {
  if (a.empty()) return b;
  return a.back() == '/' ? a + b : a + "/" + b;
}

std::string StripSlash(std::string s) {
  while (s.size() > 1 && s.back() == '/') s.pop_back();
  return s;
}

std::string Lower(std::string s) {
  for (char &c : s) c = (char)std::tolower((unsigned char)c);
  return s;
}

bool Exists(const std::string &p) {
  std::error_code ec;
  return !p.empty() && fs::exists(p, ec);
}

bool WriteText(const std::string &path, const std::string &text, std::string *error) {
  std::error_code ec;
  fs::create_directories(fs::path(path).parent_path(), ec);
  if (WriteFileAtomic(path, text)) return true;
  if (error) *error = "cannot write " + path;
  return false;
}

// The version a payload folder states; "" for none.
std::string VersionIn(const std::string &dir) {
  std::string text;
  return !dir.empty() && ReadFile(Join(dir, "VERSION"), text) ? Trim(text) : std::string();
}

// Exec value of a desktop entry: the path in double quotes.
std::string DesktopQuote(const std::string &path) {
  std::string out = "\"";
  for (char c : path) {
    if (c == '\\')
      out += "\\\\\\\\";
    else if (c == '"' || c == '`' || c == '$')
      out += std::string("\\\\") + c;
    else
      out += c;
  }
  return out + "\"";
}

}  // namespace

PcInstallOptions PcInstallOptionsFromEnv(const std::string &payload_root) {
  PcInstallOptions o;
  std::string home = Env("HOME");
  std::string data = Env("XDG_DATA_HOME");
  std::string config = Env("XDG_CONFIG_HOME");
  o.data_dir = !data.empty() ? data : (home.empty() ? std::string() : Join(home, ".local/share"));
  o.config_dir = !config.empty() ? config : (home.empty() ? std::string() : Join(home, ".config"));
  o.payload_root = payload_root;
  if (!o.config_dir.empty()) {
    o.vrpaths_file = Join(o.config_dir, "openvr/openvrpaths.vrpath");
    o.openxr_runtime_files.push_back(Join(o.config_dir, "openxr/1/active_runtime.json"));
  }
  std::string dirs = Env("XDG_CONFIG_DIRS");
  if (dirs.empty()) dirs = "/etc/xdg";
  std::stringstream ss(dirs);
  std::string d;
  while (std::getline(ss, d, ':'))
    if (!d.empty()) o.openxr_runtime_files.push_back(Join(d, "openxr/1/active_runtime.json"));
  o.openxr_runtime_files.push_back("/etc/openxr/1/active_runtime.json");
  return o;
}

std::string AppDesktopEntry(const std::string &app_dir) {
  return "[Desktop Entry]\n"
         "Type=Application\n"
         "Name=LHSync\n"
         "Comment=Lighthouse tracking for camera-tracked headsets\n"
         "Exec=" +
         DesktopQuote(Join(app_dir, "lhsync/bin/linux64/lhsync")) +
         "\n"
         "Icon=" + Join(app_dir, "lhsync.svg") + "\n"
         "Categories=Utility;\n"
         "Terminal=false\n";
}

std::string MonadoDesktopEntry(const std::string &app_dir) {
  return "[Desktop Entry]\n"
         "Type=Application\n"
         "Name=LHSync for Monado\n"
         "Comment=Lighthouse tracking for camera-tracked headsets under WiVRn and Monado\n"
         "Exec=" +
         DesktopQuote(Join(app_dir, kMonadoName)) +
         " --autostart\n"
         "Terminal=false\n"
         "NoDisplay=true\n"
         "X-GNOME-Autostart-enabled=true\n";
}

bool VrPathsListsDriver(const std::string &json_text, const std::string &driver_dir) {
  JVal root;
  if (!JParse(json_text, root)) return false;
  const JVal *d = root.get("external_drivers");
  if (!d || d->t != JVal::Arr) return false;
  std::string want = StripSlash(driver_dir);
  for (const JVal &e : d->a)
    if (e.t == JVal::Str && StripSlash(e.s) == want) return true;
  return false;
}

std::string VrPathsWithoutDriver(const std::string &json_text, const std::string &driver_dir) {
  JVal root;
  if (!JParse(json_text, root) || root.t != JVal::Obj) return std::string();
  const std::string gone = StripSlash(driver_dir);
  for (auto &member : root.o) {
    if (member.first != "external_drivers" || member.second.t != JVal::Arr) continue;
    std::vector<JVal> &list = member.second.a;
    const size_t before = list.size();
    list.erase(std::remove_if(list.begin(), list.end(),
                              [&gone](const JVal &e) { return e.t == JVal::Str && StripSlash(e.s) == gone; }),
               list.end());
    return list.size() == before ? std::string() : JWrite(root, 1) + "\n";
  }
  return std::string();
}

std::string VrPathsRuntime(const std::string &json_text) {
  JVal root;
  if (!JParse(json_text, root)) return std::string();
  const JVal *r = root.get("runtime");
  if (!r || r->t != JVal::Arr || r->a.empty() || r->a[0].t != JVal::Str) return std::string();
  return r->a[0].s;
}

bool IsMonadoRuntimeManifest(const std::string &json_text, const std::string &path) {
  auto named = [](const std::string &s) {
    std::string l = Lower(s);
    return l.find("monado") != std::string::npos || l.find("wivrn") != std::string::npos;
  };
  JVal root;
  if (JParse(json_text, root)) {
    if (const JVal *r = root.get("runtime")) {
      const JVal *name = r->get("name");
      const JVal *lib = r->get("library_path");
      if (name && name->t == JVal::Str && named(name->s)) return true;
      if (lib && lib->t == JVal::Str && named(fs::path(lib->s).filename().string())) return true;
      const JVal *mnd = r->get("MND_libmonado_path");  // any runtime made of Monado, whatever its name
      if (mnd && mnd->t == JVal::Str && !mnd->s.empty()) return true;
    }
  }
  return named(fs::path(path).filename().string());
}

int StopByName(const std::string &name) {
  int n = 0;
  std::error_code ec;
  uid_t uid = getuid();
  pid_t self = getpid();
  for (fs::directory_iterator it("/proc", ec), end; !ec && it != end; it.increment(ec)) {
    std::string pid_text = it->path().filename().string();
    if (pid_text.empty() || !std::all_of(pid_text.begin(), pid_text.end(), ::isdigit)) continue;
    pid_t pid = (pid_t)std::atol(pid_text.c_str());
    if (pid == self) continue;
    struct stat st;
    if (stat(it->path().c_str(), &st) != 0 || st.st_uid != uid) continue;
    std::string comm;
    if (!ReadFile(Join(it->path().string(), "comm"), comm)) continue;
    while (!comm.empty() && (comm.back() == '\n' || comm.back() == '\r')) comm.pop_back();
    if (comm != name) continue;
    if (kill(pid, SIGTERM) == 0) n++;
  }
  return n;
}

// ---------------------------------------------------------------------------------------------------------------------

PcInstall::PcInstall(PcInstallOptions options) : opt_(std::move(options)) {}

std::string PcInstall::AppDir() const { return Join(opt_.data_dir, "LHSync/app"); }
std::string PcInstall::DriverDir() const { return Join(AppDir(), "lhsync"); }
std::string PcInstall::DesktopFile() const { return Join(opt_.data_dir, "applications/lhsync.desktop"); }
std::string PcInstall::AutostartFile() const { return Join(opt_.config_dir, "autostart/lhsync-monado.desktop"); }
std::string PcInstall::MonadoExe() const { return Join(AppDir(), kMonadoName); }

std::string PcInstall::VrPathReg() const {
  if (!opt_.vrpathreg.empty()) return opt_.vrpathreg;
  std::string text;
  if (opt_.vrpaths_file.empty() || !ReadFile(opt_.vrpaths_file, text)) return std::string();
  std::string runtime = VrPathsRuntime(text);
  return runtime.empty() ? std::string() : Join(runtime, "bin/vrpathreg.sh");
}

PcFacts PcInstall::Read() const {
  PcFacts f;
  std::string text;
  if (!opt_.vrpaths_file.empty() && ReadFile(opt_.vrpaths_file, text)) {
    f.steamvr = true;
    f.driver_installed = VrPathsListsDriver(text, DriverDir());
  }
  for (const std::string &p : opt_.openxr_runtime_files) {
    std::string manifest;
    if (!Exists(p) || !ReadFile(p, manifest)) continue;
    std::error_code ec;
    fs::path target = fs::canonical(p, ec);
    f.monado_runtime = IsMonadoRuntimeManifest(manifest, ec ? p : target.string());
    break;
  }
  f.monado_enabled = Exists(AutostartFile());
  f.monado_pending = f.monado_enabled && Exists(Join(opt_.config_dir, "environment.d/60-lhsync.conf")) && !Link().Active();
  if (f.driver_installed || f.monado_enabled) {
    const std::string offered = VersionIn(opt_.payload_root);
    if (VersionLess(VersionIn(AppDir()), offered)) f.update = offered;
  }
  return f;
}

platform::DriverLink PcInstall::Link() const {
  platform::DriverLink link;
  link.steam = opt_.steam_dir;
  link.data_dir = opt_.data_dir;
  link.config_dir = opt_.config_dir;
  link.shim = Join(AppDir(), "driver_lighthouse.so");
  return link;
}

bool PcInstall::CopyPayload(std::string *error) {
  if (opt_.data_dir.empty()) {
    if (error) *error = "no data folder (HOME is not set)";
    return false;
  }
  std::error_code ec;
  if (opt_.payload_root.empty() || !fs::is_directory(fs::path(opt_.payload_root) / "lhsync", ec)) {
    if (error) *error = "no payload: the folder lhsync is absent from " + opt_.payload_root;
    return false;
  }
  fs::path src = fs::weakly_canonical(opt_.payload_root, ec);
  fs::path dst = fs::weakly_canonical(AppDir(), ec);
  if (!ec && src == dst) return true;  // the app runs from the installed copy
  std::string staging = AppDir() + ".new";
  fs::remove_all(staging, ec);
  fs::create_directories(staging, ec);
  fs::copy(opt_.payload_root, staging, fs::copy_options::recursive | fs::copy_options::copy_symlinks, ec);
  if (ec) {
    if (error) *error = "copy to " + staging + ": " + ec.message();
    fs::remove_all(staging, ec);
    return false;
  }
  fs::remove_all(AppDir(), ec);
  fs::rename(staging, AppDir(), ec);
  if (ec) {
    if (error) *error = "rename to " + AppDir() + ": " + ec.message();
    return false;
  }
  return true;
}

PcInstall::Reg PcInstall::RunVrPathReg(const char *verb, std::string *error) {
  std::string exe = VrPathReg();
  if (exe.empty()) {
    if (error) *error = "vrpathreg not found: openvrpaths.vrpath names no runtime";
    return Reg::Missing;
  }
  std::vector<std::string> args = {verb, DriverDir()};
  platform::RunResult r = opt_.run ? opt_.run(exe, args, opt_.command_timeout_s)
                                   : platform::RunProcess(exe, args, opt_.command_timeout_s);
  if (!r.started) {
    if (error) *error = "vrpathreg: " + r.error;
    return Reg::Missing;
  }
  if (r.timed_out || r.exit_code != 0) {
    std::string line = LastLine(r.output);
    if (error)
      *error = "vrpathreg " + std::string(verb) + ": " +
               (line.empty() ? (r.timed_out ? std::string("timed out") : "exit code " + std::to_string(r.exit_code))
                             : line);
    return Reg::Refused;
  }
  return Reg::Done;
}

bool PcInstall::InstallDriver(std::string *error) {
  // Nothing is copied without a vrpathreg to run, and a registration that fails leaves nothing it copied.
  if (std::string reg = VrPathReg(); reg.empty() || access(reg.c_str(), X_OK) != 0) {
    if (error) *error = "vrpathreg not found: start SteamVR once, then install again";
    return false;
  }
  const bool had_app = Exists(AppDir()), had_entry = Exists(DesktopFile());
  if (!CopyPayload(error)) return false;
  if (WriteText(DesktopFile(), AppDesktopEntry(AppDir()), error) && RunVrPathReg("adddriver", error) == Reg::Done)
    return true;
  std::error_code ec;
  if (!had_entry) fs::remove(DesktopFile(), ec);
  if (!had_app) fs::remove_all(AppDir(), ec);
  return false;
}

bool PcInstall::UninstallDriver(std::string *error) {
  // vrpathreg ran and refused: SteamVR still lists the driver, so its files stay and a second try can finish.
  // Without a vrpathreg SteamVR is gone, and the driver's entry is taken out of openvrpaths.vrpath here.
  std::string why;
  const Reg reg = RunVrPathReg("removedriver", &why);
  if (reg == Reg::Refused) {
    if (error) *error = why;
    return false;
  }
  if (std::string text; reg == Reg::Missing && ReadFile(opt_.vrpaths_file, text)) {
    const std::string without = VrPathsWithoutDriver(text, DriverDir());
    if (!without.empty() && !WriteText(opt_.vrpaths_file, without, error)) return false;
  }
  std::error_code ec;
  fs::remove(DesktopFile(), ec);
  // (the link's driver is in AppDir: a link that stays needs it)
  if (!Exists(AutostartFile()) && Link().Disable(nullptr)) fs::remove_all(AppDir(), ec);
  return true;
}

bool PcInstall::SetMonado(bool on, std::string *error) {
  if (on) {
    if (opt_.config_dir.empty()) {
      if (error) *error = "no config folder (HOME is not set)";
      return false;
    }
    const bool had_app = Exists(AppDir());
    if (!CopyPayload(error)) return false;
    if (!Link().Enable(error) || !WriteText(AutostartFile(), MonadoDesktopEntry(AppDir()), error)) {
      std::error_code ec;
      if (Link().Disable(nullptr) && !had_app) fs::remove_all(AppDir(), ec);
      return false;
    }
    std::string exe = MonadoExe();
    // (--until-gone: a runtime that is up has loaded its driver already, and nothing else starts LHSync for it)
    bool started = opt_.start ? opt_.start(exe)
                              : platform::StartDetached(exe, {"--autostart", "--until-gone"}, "", nullptr, error);
    if (!started && error && error->empty()) *error = "cannot start " + exe;
    return started;
  }
  std::error_code ec;
  fs::remove(AutostartFile(), ec);
  // (first: one that is still starting makes the link again)
  if (opt_.stop)
    opt_.stop(kMonadoName);
  else
    StopByName(kMonadoName);
  const bool unlinked = Link().Disable(nullptr);
  if (Exists(AutostartFile())) {
    if (error) *error = "cannot remove " + AutostartFile();
    return false;
  }
  if (unlinked && !Read().driver_installed) fs::remove_all(AppDir(), ec);  // (as UninstallDriver does without this setting)
  return true;
}

}  // namespace setup
}  // namespace lhsync
