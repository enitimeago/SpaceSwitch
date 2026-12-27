// PC install (Linux) in a temporary folder with a fake vrpathreg.sh.
#include <signal.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <random>
#include <set>
#include <string>
#include <vector>

#include "app/setup/pc_install_linux.h"
#include "app/setup/setup_runner.h"
#include "core/util/files.h"
#include "platform/clock.h"
#include "third_party/doctest/doctest.h"

using namespace lhsync;
using namespace lhsync::setup;
namespace fs = std::filesystem;

namespace {

void Write(const fs::path &p, const std::string &text, bool exec = false) {
  fs::create_directories(p.parent_path());
  std::ofstream f(p, std::ios::binary | std::ios::trunc);
  f << text;
  f.close();
  if (exec) chmod(p.c_str(), 0755);
}

std::string Read(const fs::path &p) {
  std::string s;
  ReadFile(p.string(), s);
  return s;
}

// A temporary home with config, data, a payload, a SteamVR runtime with a fake vrpathreg.sh and an OpenXR manifest.
struct Sandbox {
  fs::path root, home, config, data, payload, runtime, vrpaths;
  std::vector<std::string> started;
  std::vector<std::string> stopped;

  Sandbox() {
    std::random_device rd;
    root = fs::temp_directory_path() / ("lhsync-pc-" + std::to_string(getpid()) + "-" + std::to_string(rd() % 100000));
    fs::remove_all(root);
    home = root / "home";
    config = home / ".config";
    data = home / ".local" / "share";
    payload = root / "AppDir" / "usr" / "share" / "lhsync";
    runtime = root / "SteamVR";
    vrpaths = config / "openvr" / "openvrpaths.vrpath";
    Write(payload / "lhsync" / "driver.vrdrivermanifest", "{\"name\":\"lhsync\"}\n");
    Write(payload / "lhsync" / "bin" / "linux64" / "driver_lhsync.so", "so");
    Write(payload / "lhsync" / "bin" / "linux64" / "lhsync", "#!/bin/sh\n", true);
    Write(payload / "lhsync-monado", "#!/bin/sh\n", true);
    Write(payload / "driver_lighthouse.so", "shim");
    Write(payload / "headset-parts" / "part.zip", "zip");
    Write(payload / "VERSION", "2.1.0\n");
    // Steam with a SteamVR that has a base station driver.
    Write(home / ".steam" / "root" / "steamapps" / "libraryfolders.vdf", "\"path\"\t\"" + (root / "library").string() + "\"\n");
    Write(root / "library" / "steamapps" / "common" / "SteamVR" / "drivers" / "lighthouse" / "bin" / "linux64" /
              "driver_lighthouse.so", "valve");
    WriteVrPaths("");
    std::string script =
        "#!/bin/sh\n"
        "echo \"$@\" >> '" + (root / "vrpathreg.log").string() + "'\n"
        "if [ -f '" + (root / "vrpathreg.fail").string() + "' ]; then echo 'vrpathreg: driver path not found'; exit 3; fi\n"
        "if [ \"$1\" = adddriver ]; then d=\"\\\"$2\\\"\"; else d=''; fi\n"
        "printf '{\"config\":[\"%s\"],\"external_drivers\":[%s],\"runtime\":[\"%s\"],\"version\":1}\\n' '" +
        (root / "steamcfg").string() + "' \"$d\" '" + runtime.string() + "' > '" + vrpaths.string() + "'\n";
    Write(runtime / "bin" / "vrpathreg.sh", script, true);
  }
  ~Sandbox() { fs::remove_all(root); }

  void WriteVrPaths(const std::string &drivers) {
    Write(vrpaths, "{\"config\":[\"" + (root / "steamcfg").string() + "\"],\"external_drivers\":[" + drivers +
                       "],\"runtime\":[\"" + runtime.string() + "\"],\"version\":1}\n");
  }

  PcInstallOptions Options() {
    PcInstallOptions o;
    o.data_dir = data.string();
    o.config_dir = config.string();
    o.payload_root = payload.string();
    o.vrpaths_file = vrpaths.string();
    o.steam_dir = (home / ".steam" / "root").string();
    o.openxr_runtime_files = {(config / "openxr" / "1" / "active_runtime.json").string(),
                              (root / "etc" / "openxr" / "1" / "active_runtime.json").string()};
    o.start = [this](const std::string &exe) {
      started.push_back(exe);
      return true;
    };
    o.stop = [this](const std::string &name) {
      stopped.push_back(name);
      return 1;
    };
    return o;
  }

  std::string Log() { return Read(root / "vrpathreg.log"); }

  // Every file under root, relative.
  std::set<std::string> Files() {
    std::set<std::string> out;
    for (auto &e : fs::recursive_directory_iterator(root))
      if (e.is_regular_file()) out.insert(fs::relative(e.path(), root).string());
    return out;
  }
};

}  // namespace

TEST_CASE("pc_install: install, uninstall and a second install") {
  Sandbox sb;
  PcInstall pc(sb.Options());
  PcFacts f = pc.Read();
  CHECK(f.steamvr);
  CHECK_FALSE(f.driver_installed);
  CHECK_FALSE(f.monado_enabled);
  CHECK(pc.VrPathReg() == (sb.runtime / "bin" / "vrpathreg.sh").string());

  std::string error;
  REQUIRE_MESSAGE(pc.InstallDriver(&error), error);
  fs::path app = sb.data / "LHSync" / "app";
  CHECK(pc.AppDir() == app.string());
  CHECK(fs::is_regular_file(app / "lhsync" / "driver.vrdrivermanifest"));
  CHECK(fs::is_regular_file(app / "lhsync" / "bin" / "linux64" / "driver_lhsync.so"));
  CHECK(fs::is_regular_file(app / "lhsync-monado"));
  CHECK(fs::is_regular_file(app / "headset-parts" / "part.zip"));
  CHECK(access((app / "lhsync" / "bin" / "linux64" / "lhsync").c_str(), X_OK) == 0);
  CHECK_FALSE(fs::exists(app.string() + ".new"));
  CHECK(Read(sb.data / "applications" / "lhsync.desktop") ==
        "[Desktop Entry]\n"
        "Type=Application\n"
        "Name=LHSync\n"
        "Comment=Lighthouse tracking for camera-tracked headsets\n"
        "Exec=\"" + (app / "lhsync" / "bin" / "linux64" / "lhsync").string() + "\"\n"
        "Icon=" + (app / "lhsync.svg").string() + "\n"
        "Categories=Utility;\n"
        "Terminal=false\n");
  CHECK(sb.Log() == "adddriver " + (app / "lhsync").string() + "\n");
  CHECK(pc.Read().driver_installed);

  REQUIRE_MESSAGE(pc.UninstallDriver(&error), error);
  CHECK(sb.Log() == "adddriver " + (app / "lhsync").string() + "\nremovedriver " + (app / "lhsync").string() + "\n");
  CHECK_FALSE(fs::exists(sb.data / "applications" / "lhsync.desktop"));
  CHECK_FALSE(fs::exists(app));
  CHECK_FALSE(pc.Read().driver_installed);

  REQUIRE_MESSAGE(pc.InstallDriver(&error), error);
  CHECK(pc.Read().driver_installed);
  REQUIRE_MESSAGE(pc.InstallDriver(&error), error);  // over an installed copy
  CHECK(fs::is_regular_file(app / "lhsync" / "driver.vrdrivermanifest"));
  CHECK(pc.Read().driver_installed);
}

TEST_CASE("pc_install: a missing openvrpaths.vrpath") {
  Sandbox sb;
  fs::remove(sb.vrpaths);
  PcInstall pc(sb.Options());
  PcFacts f = pc.Read();
  CHECK_FALSE(f.steamvr);
  CHECK_FALSE(f.driver_installed);
  CHECK(pc.VrPathReg().empty());
  std::string error;
  CHECK_FALSE(pc.InstallDriver(&error));
  CHECK(error.find("vrpathreg not found") != std::string::npos);
  CHECK(sb.Log().empty());
}

TEST_CASE("pc_install: a failing vrpathreg") {
  Sandbox sb;
  PcInstall pc(sb.Options());
  fs::path app = sb.data / "LHSync" / "app", entry = sb.data / "applications" / "lhsync.desktop";
  std::string error;
  // A registration that fails leaves nothing it copied.
  Write(sb.root / "vrpathreg.fail", "");
  CHECK_FALSE(pc.InstallDriver(&error));
  CHECK(error == "vrpathreg adddriver: vrpathreg: driver path not found");
  CHECK_FALSE(pc.Read().driver_installed);
  CHECK_FALSE(fs::exists(app));
  CHECK_FALSE(fs::exists(entry));

  // An uninstall that vrpathreg refuses keeps the files SteamVR still lists; the next try finishes.
  fs::remove(sb.root / "vrpathreg.fail");
  REQUIRE_MESSAGE(pc.InstallDriver(&error), error);
  Write(sb.root / "vrpathreg.fail", "");
  CHECK_FALSE(pc.UninstallDriver(&error));
  CHECK(error == "vrpathreg removedriver: vrpathreg: driver path not found");
  CHECK(fs::is_regular_file(app / "lhsync" / "driver.vrdrivermanifest"));
  CHECK(fs::is_regular_file(entry));
  CHECK(pc.Read().driver_installed);
  fs::remove(sb.root / "vrpathreg.fail");
  REQUIRE_MESSAGE(pc.UninstallDriver(&error), error);
  CHECK_FALSE(fs::exists(app));
  CHECK_FALSE(pc.Read().driver_installed);

  // Without a vrpathreg to run, nothing is copied.
  PcInstallOptions o = sb.Options();
  o.vrpathreg = (sb.root / "no-such-vrpathreg").string();
  PcInstall missing(o);
  CHECK_FALSE(missing.InstallDriver(&error));
  CHECK(error.rfind("vrpathreg", 0) == 0);
  CHECK_FALSE(fs::exists(app));
}

TEST_CASE("pc_install: uninstall after SteamVR is gone") {
  Sandbox sb;
  PcInstall pc(sb.Options());
  std::string error;
  REQUIRE_MESSAGE(pc.InstallDriver(&error), error);
  fs::remove_all(sb.runtime);  // its vrpathreg with it; openvrpaths.vrpath still lists the driver
  REQUIRE(pc.Read().driver_installed);
  REQUIRE_MESSAGE(pc.UninstallDriver(&error), error);
  CHECK_FALSE(pc.Read().driver_installed);
  CHECK_FALSE(fs::exists(sb.data / "LHSync" / "app"));
  CHECK_FALSE(fs::exists(sb.data / "applications" / "lhsync.desktop"));
  // The file's other entries stay.
  std::string text = Read(sb.vrpaths);
  CHECK(VrPathsRuntime(text) == sb.runtime.string());
  CHECK(text.find((sb.root / "steamcfg").string()) != std::string::npos);
  CHECK(text.find("\"version\"") != std::string::npos);
}

TEST_CASE("pc_install: no payload") {
  Sandbox sb;
  PcInstallOptions o = sb.Options();
  o.payload_root = (sb.root / "empty").string();
  PcInstall pc(o);
  std::string error;
  CHECK_FALSE(pc.InstallDriver(&error));
  CHECK(error.find("no payload") != std::string::npos);
  CHECK_FALSE(pc.SetMonado(true, &error));
  CHECK_FALSE(fs::exists(sb.config / "autostart" / "lhsync-monado.desktop"));
  CHECK(sb.Log().empty());
}

TEST_CASE("pc_install: the autostart toggle") {
  Sandbox sb;
  PcInstall pc(sb.Options());
  CHECK_FALSE(pc.Read().monado_runtime);
  Write(sb.config / "openxr" / "1" / "active_runtime.json",
        "{\"file_format_version\":\"1.0.0\",\"runtime\":{\"name\":\"WiVRn\",\"library_path\":\"../../lib/"
        "libopenxr_wivrn.so\"}}\n");
  CHECK(pc.Read().monado_runtime);

  std::string error;
  REQUIRE_MESSAGE(pc.SetMonado(true, &error), error);
  fs::path app = sb.data / "LHSync" / "app";
  fs::path autostart = sb.config / "autostart" / "lhsync-monado.desktop";
  CHECK(Read(autostart) ==
        "[Desktop Entry]\n"
        "Type=Application\n"
        "Name=LHSync for Monado\n"
        "Comment=Lighthouse tracking for camera-tracked headsets under WiVRn and Monado\n"
        "Exec=\"" + (app / "lhsync-monado").string() + "\" --autostart\n"
        "Terminal=false\n"
        "NoDisplay=true\n"
        "X-GNOME-Autostart-enabled=true\n");
  CHECK(fs::is_regular_file(app / "lhsync-monado"));
  REQUIRE(sb.started.size() == 1);
  CHECK(sb.started[0] == (app / "lhsync-monado").string());
  CHECK(pc.Read().monado_enabled);

  // The driver row's uninstall keeps the payload while the Monado host is enabled.
  REQUIRE(pc.InstallDriver(&error));
  REQUIRE(pc.UninstallDriver(&error));
  CHECK(fs::is_regular_file(app / "lhsync-monado"));

  // "Log out and in" shows from the variable's writing until a login has it.
  fs::path variable = sb.config / "environment.d" / "60-lhsync.conf";
  CHECK(fs::exists(variable));
  CHECK(pc.Read().monado_pending);
  {
    fs::path folder = sb.data / "LHSync" / "steamvr";
    const char *env = getenv("STEAMVR_PATH");
    const std::string saved = env ? env : "";
    setenv("STEAMVR_PATH", folder.c_str(), 1);
    CHECK_FALSE(pc.Read().monado_pending);
    if (env) setenv("STEAMVR_PATH", saved.c_str(), 1);
    else unsetenv("STEAMVR_PATH");
  }
  REQUIRE_MESSAGE(pc.SetMonado(false, &error), error);
  CHECK_FALSE(fs::exists(autostart));
  CHECK_FALSE(fs::exists(variable));
  REQUIRE(sb.stopped.size() == 1);
  CHECK(sb.stopped[0] == "lhsync-monado");
  CHECK_FALSE(pc.Read().monado_enabled);
  CHECK_FALSE(fs::exists(app));  // (the driver is uninstalled too: nothing of LHSync's is left)
}

TEST_CASE("pc_install: the autostart toggle without SteamVR says so and stays off") {
  Sandbox sb;
  fs::remove_all(sb.root / "library");
  PcInstall pc(sb.Options());
  std::string error;
  CHECK_FALSE(pc.SetMonado(true, &error));
  CHECK(error == "SteamVR isn't installed");
  CHECK_FALSE(pc.Read().monado_enabled);
  CHECK(sb.started.empty());
  CHECK_FALSE(fs::exists(sb.data / "LHSync" / "app"));
}

TEST_CASE("pc_install: turning the setting off ends lhsync-monado before the link is undone") {
  Sandbox sb;
  PcInstallOptions o = sb.Options();
  fs::path variable = sb.config / "environment.d" / "60-lhsync.conf";
  bool linked = false;
  o.stop = [&](const std::string &) {
    linked = fs::exists(variable);  // (an lhsync-monado that is still starting writes it again)
    return 1;
  };
  PcInstall pc(o);
  std::string error;
  REQUIRE_MESSAGE(pc.SetMonado(true, &error), error);
  REQUIRE_MESSAGE(pc.SetMonado(false, &error), error);
  CHECK(linked);
  CHECK_FALSE(fs::exists(variable));
}

TEST_CASE("pc_install: a newer payload updates what is installed") {
  Sandbox sb;
  PcInstall pc(sb.Options());
  std::string error;
  CHECK(pc.Read().update.empty());  // nothing is installed
  REQUIRE_MESSAGE(pc.InstallDriver(&error), error);
  CHECK(pc.Read().update.empty());
  Write(sb.payload / "VERSION", "2.2.0\n");
  Write(sb.payload / "lhsync" / "bin" / "linux64" / "driver_lhsync.so", "so 2.2.0");
  CHECK(pc.Read().update == "2.2.0");
  REQUIRE_MESSAGE(pc.InstallDriver(&error), error);
  CHECK(pc.Read().update.empty());
  CHECK(Read(sb.data / "LHSync" / "app" / "lhsync" / "bin" / "linux64" / "driver_lhsync.so") == "so 2.2.0");
  Write(sb.payload / "VERSION", "2.1.0\n");
  CHECK(pc.Read().update.empty());  // an older one is no update
  fs::remove(sb.data / "LHSync" / "app" / "VERSION");
  CHECK(pc.Read().update == "2.1.0");  // installed by a version that wrote none
}

TEST_CASE("pc_install: a full disk leaves openvrpaths.vrpath as it was") {
  Sandbox sb;
  PcInstall pc(sb.Options());
  std::string error;
  REQUIRE_MESSAGE(pc.InstallDriver(&error), error);
  fs::remove_all(sb.runtime);
  const std::string before = Read(sb.vrpaths);
  // Writes past 16 bytes fail, as on a full disk.
  rlimit old{};
  REQUIRE(getrlimit(RLIMIT_FSIZE, &old) == 0);
  auto handler = signal(SIGXFSZ, SIG_IGN);
  rlimit small{16, old.rlim_max};
  setrlimit(RLIMIT_FSIZE, &small);
  bool ok = pc.UninstallDriver(&error);
  setrlimit(RLIMIT_FSIZE, &old);
  signal(SIGXFSZ, handler);
  CHECK_FALSE(ok);
  CHECK(error == "cannot write " + sb.vrpaths.string());
  CHECK(Read(sb.vrpaths) == before);
}

TEST_CASE("pc_install: the rows stay while the setting is on") {
  Sandbox sb;
  std::string error;
  REQUIRE_MESSAGE(PcInstall(sb.Options()).SetMonado(true, &error), error);
  fs::remove(sb.vrpaths);  // SteamVR never started, and another OpenXR runtime is the active one
  SetupRunner::Options o;
  o.pc_rows = true;
  o.pc = sb.Options();
  SetupRunner runner(o);
  runner.Start();
  for (int i = 0; i < 200 && !runner.rounds(); i++) platform::SleepMs(10);
  CHECK(runner.pc_rows_shown());
  runner.Stop();
}

TEST_CASE("pc_install: OpenXR runtime manifests") {
  CHECK(IsMonadoRuntimeManifest("{\"runtime\":{\"name\":\"Monado\",\"library_path\":\"x.so\"}}", "a.json"));
  CHECK(IsMonadoRuntimeManifest("{\"runtime\":{\"library_path\":\"/usr/lib/libopenxr_monado.so\"}}", "a.json"));
  CHECK(IsMonadoRuntimeManifest("{}", "/usr/share/openxr/1/openxr_wivrn.json"));
  CHECK(IsMonadoRuntimeManifest(
      "{\"runtime\":{\"name\":\"Another runtime\",\"library_path\":\"x.so\",\"MND_libmonado_path\":\"libmonado.so\"}}", "a.json"));
  CHECK_FALSE(IsMonadoRuntimeManifest("{\"runtime\":{\"name\":\"SteamVR\",\"library_path\":\"vrclient.so\"}}",
                                      "/etc/xdg/openxr/1/active_runtime.json"));
  CHECK(VrPathsListsDriver("{\"external_drivers\":[\"/a/b/\"]}", "/a/b"));
  {
    std::string without = VrPathsWithoutDriver("{\"external_drivers\":[\"/a/b/\",\"/c\"],\"version\":1}", "/a/b");
    CHECK_FALSE(VrPathsListsDriver(without, "/a/b"));
    CHECK(VrPathsListsDriver(without, "/c"));
    CHECK(without.find("\"version\": 1") != std::string::npos);
    CHECK(VrPathsWithoutDriver("{\"external_drivers\":[\"/c\"]}", "/a/b") == "");
    CHECK(VrPathsWithoutDriver("{\"external_drivers\":null}", "/a/b") == "");
    CHECK(VrPathsWithoutDriver("not json", "/a/b") == "");
  }
  CHECK_FALSE(VrPathsListsDriver("{\"external_drivers\":[\"/a/bc\"]}", "/a/b"));
  CHECK_FALSE(VrPathsListsDriver("{}", "/a/b"));
  CHECK(VrPathsRuntime("{\"runtime\":[\"/r\",\"/s\"]}") == "/r");
  CHECK(VrPathsRuntime("{\"runtime\":[]}").empty());
}

TEST_CASE("pc_install: desktop entries quote the path") {
  std::string e = AppDesktopEntry("/data/my \"app\" $x");
  CHECK(e.find("Exec=\"/data/my \\\\\"app\\\\\" \\\\$x/lhsync/bin/linux64/lhsync\"\n") != std::string::npos);
}

TEST_CASE("pc_install: options from the environment, every file in the temporary folder") {
  Sandbox sb;
  setenv("HOME", sb.home.c_str(), 1);
  unsetenv("XDG_DATA_HOME");
  unsetenv("XDG_CONFIG_HOME");
  setenv("XDG_CONFIG_DIRS", (sb.root / "etc").c_str(), 1);
  PcInstallOptions o = PcInstallOptionsFromEnv(sb.payload.string());
  CHECK(o.data_dir == sb.data.string());
  CHECK(o.config_dir == sb.config.string());
  CHECK(o.vrpaths_file == sb.vrpaths.string());
  REQUIRE(o.openxr_runtime_files.size() >= 2);
  CHECK(o.openxr_runtime_files[0] == (sb.config / "openxr" / "1" / "active_runtime.json").string());
  CHECK(o.openxr_runtime_files[1] == (sb.root / "etc" / "openxr" / "1" / "active_runtime.json").string());

  std::set<std::string> before = sb.Files();
  o.start = [](const std::string &) { return true; };
  o.stop = [](const std::string &) { return 0; };
  PcInstall pc(o);
  std::string error;
  REQUIRE_MESSAGE(pc.InstallDriver(&error), error);
  REQUIRE_MESSAGE(pc.SetMonado(true, &error), error);
  for (const std::string &p : {pc.AppDir(), pc.DriverDir(), pc.DesktopFile(), pc.AutostartFile(), pc.MonadoExe()})
    CHECK(p.rfind(sb.root.string() + "/", 0) == 0);
  std::set<std::string> after = sb.Files();
  CHECK(after.size() > before.size());
  REQUIRE(pc.SetMonado(false, &error));
  REQUIRE(pc.UninstallDriver(&error));
  CHECK_FALSE(fs::exists(pc.AppDir()));
}
