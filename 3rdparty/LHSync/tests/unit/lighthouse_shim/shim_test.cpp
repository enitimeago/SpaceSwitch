#include <dlfcn.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

#include "openvr_driver.h"
#include "platform/clock.h"
#include "platform/driver_link.h"
#include "third_party/doctest/doctest.h"

namespace fs = std::filesystem;
using lhsync::platform::DriverLink;

namespace {

void Write(const fs::path &p, const std::string &text) {
  fs::create_directories(p.parent_path());
  std::ofstream(p) << text;
}
std::string Read(const fs::path &p) {
  std::stringstream s;
  s << std::ifstream(p).rdbuf();
  return s.str();
}

const char kBin[] = "drivers/lighthouse/bin/linux64";

struct Setup {
  fs::path root;
  fs::path vr;
  DriverLink link;
  Setup() {
    std::string t = (fs::temp_directory_path() / "lhsync-link-XXXXXX").string();
    root = mkdtemp(&t[0]);
    vr = root / "library/steamapps/common/SteamVR";
    Write(root / "steam/steamapps/libraryfolders.vdf",
          "\"libraryfolders\"\n{\n\t\"0\"\n\t{\n\t\t\"path\"\t\t\"" + (root / "gone").string() + "\"\n\t}\n\t\"1\"\n\t{\n\t\t\"path\"\t\t\"" +
              (root / "library").string() + "\"\n\t}\n}\n");
    Write(vr / "resources/x.txt", "x"), Write(vr / "drivers/other/y", "y"), Write(vr / "drivers/lighthouse/resources/z", "z");
    Write(vr / kBin / "other.so", "other");
    fs::copy_file(FAKE_PATH, vr / kBin / "driver_lighthouse.so");
    Write(root / "app/lhsync-monado", "#!/bin/sh\necho \"$@\" >\"" + (root / "ran").string() + "\"\n");
    fs::permissions(root / "app/lhsync-monado", fs::perms::owner_all);
    fs::copy_file(SHIM_PATH, root / "app/driver_lighthouse.so");
    link.steam = (root / "steam").string(), link.data_dir = (root / "data").string();
    link.config_dir = (root / "config").string(), link.shim = (root / "app/driver_lighthouse.so").string();
  }
  ~Setup() { fs::remove_all(root); }
  fs::path Conf() const { return root / "config/environment.d/60-lhsync.conf"; }
};

struct Host : vr::IVRServerDriverHost {
  int added = 0;
  bool TrackedDeviceAdded(const char *, vr::ETrackedDeviceClass, vr::ITrackedDeviceServerDriver *d) override {
    return d->Activate((uint32_t)++added) == vr::VRInitError_None;
  }
  void TrackedDevicePoseUpdated(uint32_t, const vr::DriverPose_t &, uint32_t) override {}
  void VsyncEvent(double) override {}
  void VendorSpecificEvent(uint32_t, vr::EVREventType, const vr::VREvent_Data_t &, double) override {}
  bool IsExiting() override { return false; }
  bool PollNextEvent(vr::VREvent_t *, uint32_t) override { return false; }
  void GetRawTrackedDevicePoses(float, vr::TrackedDevicePose_t *, uint32_t) override {}
  void RequestRestart(const char *, const char *, const char *, const char *) override {}
  uint32_t GetFrameTimings(vr::Compositor_FrameTiming *, uint32_t) override { return 0; }
  void SetDisplayEyeToHead(uint32_t, const vr::HmdMatrix34_t &, const vr::HmdMatrix34_t &) override {}
  void SetDisplayProjectionRaw(uint32_t, const vr::HmdRect2_t &, const vr::HmdRect2_t &) override {}
  void SetRecommendedRenderTargetSize(uint32_t, uint32_t, uint32_t) override {}
};
struct Properties : vr::IVRProperties {
  int writes = 0;
  vr::ETrackedPropertyError ReadPropertyBatch(vr::PropertyContainerHandle_t, vr::PropertyRead_t *, uint32_t) override { return vr::TrackedProp_Success; }
  vr::ETrackedPropertyError WritePropertyBatch(vr::PropertyContainerHandle_t, vr::PropertyWrite_t *, uint32_t) override {
    writes++;
    return vr::TrackedProp_Success;
  }
  const char *GetPropErrorNameFromEnum(vr::ETrackedPropertyError) override { return ""; }
  vr::PropertyContainerHandle_t TrackedDeviceToPropertyContainer(vr::TrackedDeviceIndex_t i) override { return i + 100; }
};
struct Context : vr::IVRDriverContext {
  Host host;
  Properties props;
  void *GetGenericInterface(const char *v, vr::EVRInitError *) override {
    if (!strcmp(v, vr::IVRServerDriverHost_Version)) return static_cast<vr::IVRServerDriverHost *>(&host);
    if (!strcmp(v, vr::IVRProperties_Version)) return static_cast<vr::IVRProperties *>(&props);
    return nullptr;
  }
  vr::DriverHandle_t GetDriverHandle() override { return 42; }
};

}  // namespace

TEST_CASE("driver link: a SteamVR folder of links with LHSync's driver in it") {
  Setup s;
  std::string error;
  unsetenv("STEAMVR_PATH");
  REQUIRE_MESSAGE(s.link.Enable(&error), error);
  const fs::path f = s.link.Folder();
  CHECK(Read(f / "resources/x.txt") == "x");
  CHECK(Read(f / "drivers/other/y") == "y");
  CHECK(Read(f / "drivers/lighthouse/resources/z") == "z");
  CHECK(Read(f / kBin / "other.so") == "other");
  CHECK(fs::equivalent(f / kBin / "driver_lighthouse.so", s.link.shim));
  CHECK(fs::equivalent(f / kBin / "driver_lighthouse.real.so", s.vr / kBin / "driver_lighthouse.so"));
  CHECK(Read(s.Conf()).find("\nSTEAMVR_PATH=" + s.link.Folder() + "\n") != std::string::npos);
  CHECK_FALSE(s.link.Active());
  setenv("STEAMVR_PATH", s.link.Folder().c_str(), 1);
  CHECK(s.link.Active());

  // Again, after an update of SteamVR.
  Write(s.vr / "new.txt", "new"), fs::remove_all(s.vr / "resources");
  REQUIRE_MESSAGE(s.link.Enable(&error), error);
  CHECK(Read(f / "new.txt") == "new");
  CHECK_FALSE(fs::is_symlink(f / "resources"));
  CHECK(fs::exists(s.vr / "drivers/other/y"));

  // Off: what still has the variable gets the real driver.
  REQUIRE(s.link.Disable(&error));
  CHECK_FALSE(fs::exists(s.Conf()));
  CHECK_FALSE(s.link.Active());
  CHECK(fs::equivalent(f / kBin / "driver_lighthouse.so", s.vr / kBin / "driver_lighthouse.so"));
  REQUIRE(s.link.Disable(&error));
  unsetenv("STEAMVR_PATH");
}

TEST_CASE("driver link: off while SteamVR's driver file is away") {
  Setup s;
  std::string error;
  REQUIRE_MESSAGE(s.link.Enable(&error), error);
  const fs::path bin = fs::path(s.link.Folder()) / kBin;
  fs::remove(s.vr / kBin / "driver_lighthouse.so");  // (an update of SteamVR is replacing it)
  REQUIRE(s.link.Disable(&error));
  // LHSync's driver is out of the folder all the same: its file may be deleted next.
  CHECK(fs::read_symlink(bin / "driver_lighthouse.so") == s.vr / kBin / "driver_lighthouse.so");
  CHECK_FALSE(fs::is_symlink(bin / "driver_lighthouse.real.so"));
  CHECK_FALSE(fs::exists(s.Conf()));
}

TEST_CASE("driver link: no SteamVR") {
  Setup s;
  fs::remove_all(s.vr);
  std::string error;
  CHECK_FALSE(s.link.Enable(&error));
  CHECK(error == "SteamVR isn't installed");
  CHECK_FALSE(fs::exists(s.Conf()));
}

TEST_CASE("driver link: a setting that cannot be taken away is an error") {
  if (geteuid() == 0) return;  // (root removes it)
  Setup s;
  std::string error;
  REQUIRE_MESSAGE(s.link.Enable(&error), error);
  fs::permissions(s.Conf().parent_path(), fs::perms::owner_read | fs::perms::owner_exec);
  CHECK_FALSE(s.link.Disable(&error));
  CHECK_FALSE(error.empty());
  CHECK(fs::exists(s.Conf()));
  CHECK(fs::exists(fs::path(s.link.Folder()) / kBin / "driver_lighthouse.real.so"));  // the link stays whole
  fs::permissions(s.Conf().parent_path(), fs::perms::owner_all);
  CHECK(s.link.Disable(&error));
}

TEST_CASE("driver link: it hands the driver through, notes the receivers and starts LHSync") {
  Setup s;
  std::string error;
  REQUIRE_MESSAGE(s.link.Enable(&error), error);
  // openhouse installed since: Valve's driver kept next to its own, which it looks for next to this one.
  Write(s.vr / kBin / "driver_lighthouse.so.stock", "valve"), Write(s.vr / kBin / "lh-libs/a.so", "a");
  const fs::path f = s.link.Folder();
  fs::remove(f / kBin / "other.so");
  Write(f / kBin / "mine", "mine");
  setenv("XDG_RUNTIME_DIR", s.root.c_str(), 1);
  void *lib = dlopen((fs::path(s.link.Folder()) / kBin / "driver_lighthouse.so").c_str(), RTLD_LAZY);
  REQUIRE_MESSAGE(lib, dlerror());
  auto factory = (void *(*)(const char *, int *))dlsym(lib, "HmdDriverFactory");
  REQUIRE(factory);
  int e = 0;
  CHECK(factory("IVRWatchdogProvider_001", &e) == nullptr);
  CHECK(e == vr::VRInitError_Init_InterfaceNotFound);
  CHECK(Read(f / kBin / "driver_lighthouse.so.stock") == "valve");
  CHECK(Read(f / kBin / "lh-libs/a.so") == "a");
  CHECK(Read(f / kBin / "other.so") == "other");
  CHECK(Read(f / kBin / "mine") == "mine");
  CHECK(fs::equivalent(f / kBin / "driver_lighthouse.so", s.link.shim));
  auto *p = (vr::IServerTrackedDeviceProvider *)factory(vr::IServerTrackedDeviceProvider_Version, &e);
  REQUIRE(p);
  CHECK(p->ShouldBlockStandbyMode());
  Context c;
  const fs::path notes = s.root / "lhsync-receivers.json";
  Write(notes, "{\"old\": \"one\"}");
  REQUIRE(p->Init(&c) == vr::VRInitError_None);
  CHECK(Read(notes) == "{\"LHR-00000001\": \"RX-1\"}\n");
  p->RunFrame();
  CHECK(Read(notes) == "{\"LHR-00000001\": \"RX-1\", \"LHR-00000002\": \"RX-2\"}\n");
  CHECK(c.host.added == 2);
  CHECK(c.props.writes == 2);
  for (int i = 0; i < 100 && Read(s.root / "ran").empty(); i++) lhsync::platform::SleepMs(20);
  CHECK(Read(s.root / "ran") == "--until-gone\n");
  p->Cleanup();
  CHECK_FALSE(fs::exists(notes));
}
