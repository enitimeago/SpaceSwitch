// The OpenVR client functions of app/overlay_linux.cpp against a fake vrclient.so and without a runtime.
#include <dlfcn.h>
#include <unistd.h>

#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <string>

#include "third_party/doctest/doctest.h"

extern "C" {
uint32_t VR_InitInternal2(int *error, int application_type, const char *startup_info);
void VR_ShutdownInternal();
void *VR_GetGenericInterface(const char *version, int *error);
bool VR_IsInterfaceVersionValid(const char *version);
uint32_t VR_GetInitToken();
}

namespace fs = std::filesystem;

namespace {
constexpr int kNone = 0;                     // VRInitError_None
constexpr int kInstallationNotFound = 100;   // VRInitError_Init_InstallationNotFound
constexpr int kInterfaceNotFound = 105;      // VRInitError_Init_InterfaceNotFound
constexpr int kNotInitialized = 109;         // VRInitError_Init_NotInitialized
constexpr int kOverlay = 2;                  // VRApplication_Overlay
constexpr const char *kSystem = "IVRSystem_026";
constexpr const char *kOverlayInterface = "IVROverlay_028";
}  // namespace

TEST_CASE("openvr client: no runtime gives an init error") {
  fs::path dir = fs::temp_directory_path() / ("lhsync-vr-none-" + std::to_string(getpid()));
  fs::create_directories(dir);
  setenv("VR_OVERRIDE", dir.c_str(), 1);
  int e = kNone;
  VR_InitInternal2(&e, kOverlay, nullptr);
  CHECK(e == kInstallationNotFound);
  CHECK_FALSE(VR_IsInterfaceVersionValid(kSystem));
  int ge = kNone;
  CHECK(VR_GetGenericInterface(kOverlayInterface, &ge) == nullptr);
  CHECK(ge == kNotInitialized);
  fs::remove_all(dir);
}

#ifdef FAKE_VRCLIENT_PATH
TEST_CASE("openvr client: vrclient.so of the runtime path") {
  fs::path dir = fs::temp_directory_path() / ("lhsync-vr-fake-" + std::to_string(getpid()));
  fs::create_directories(dir / "bin" / "linux64");
  fs::copy_file(FAKE_VRCLIENT_PATH, dir / "bin" / "linux64" / "vrclient.so", fs::copy_options::overwrite_existing);
  setenv("VR_OVERRIDE", dir.c_str(), 1);

  uint32_t t0 = VR_GetInitToken();
  int e = 1;
  uint32_t token = VR_InitInternal2(&e, kOverlay, nullptr);
  REQUIRE(e == kNone);
  CHECK(token != t0);
  CHECK(VR_GetInitToken() == token);
  CHECK(VR_IsInterfaceVersionValid(kSystem));
  int ge = kNone;
  CHECK(VR_GetGenericInterface(kOverlayInterface, &ge) == nullptr);
  CHECK(ge == kInterfaceNotFound);

  void *lib = dlopen((dir / "bin" / "linux64" / "vrclient.so").c_str(), RTLD_NOW | RTLD_NOLOAD);
  REQUIRE(lib);
  auto counts = reinterpret_cast<void (*)(int *, int *, int *)>(dlsym(lib, "FakeVrClientCounts"));
  REQUIRE(counts);
  int inits = 0, cleanups = 0, type = -1;
  counts(&inits, &cleanups, &type);
  CHECK(inits == 1);
  CHECK(cleanups == 0);
  CHECK(type == kOverlay);

  VR_ShutdownInternal();
  counts(&inits, &cleanups, &type);
  CHECK(cleanups == 1);
  CHECK_FALSE(VR_IsInterfaceVersionValid(kSystem));
  dlclose(lib);
  fs::remove_all(dir);
}
#endif
