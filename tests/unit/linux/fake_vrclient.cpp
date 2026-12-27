// Fake vrclient.so for the OpenVR client loader test: VRClientCoreFactory returns an IVRClientCore_003 whose Init
// succeeds, which accepts every interface version and holds no interface.
#include <cstring>

namespace {

constexpr int kNone = 0;                 // VRInitError_None
constexpr int kInterfaceNotFound = 105;  // VRInitError_Init_InterfaceNotFound

// IVRClientCore_003 in vtable order; enums as int.
class IVRClientCore {
 public:
  virtual int Init(int application_type, const char *startup_info) = 0;
  virtual void Cleanup() = 0;
  virtual int IsInterfaceVersionValid(const char *version) = 0;
  virtual void *GetGenericInterface(const char *name_and_version, int *error) = 0;
  virtual bool BIsHmdPresent() = 0;
  virtual const char *GetEnglishStringForHmdError(int error) = 0;
  virtual const char *GetIDForVRInitError(int error) = 0;

 protected:
  ~IVRClientCore() = default;
};

int g_inits = 0, g_cleanups = 0, g_last_type = -1;

class FakeCore : public IVRClientCore {
 public:
  int Init(int type, const char *) override {
    g_inits++;
    g_last_type = type;
    return kNone;
  }
  void Cleanup() override { g_cleanups++; }
  int IsInterfaceVersionValid(const char *) override { return kNone; }
  void *GetGenericInterface(const char *, int *error) override {
    if (error) *error = kInterfaceNotFound;
    return nullptr;
  }
  bool BIsHmdPresent() override { return false; }
  const char *GetEnglishStringForHmdError(int) override { return "fake"; }
  const char *GetIDForVRInitError(int) override { return "fake"; }
};

FakeCore g_core;

}  // namespace

extern "C" __attribute__((visibility("default"))) void *VRClientCoreFactory(const char *name, int *rc) {
  if (std::strcmp(name, "IVRClientCore_003") != 0) {
    if (rc) *rc = 1;
    return nullptr;
  }
  if (rc) *rc = 0;
  return &g_core;
}

// Counters for the test: Init calls, Cleanup calls, application type of the last Init.
extern "C" __attribute__((visibility("default"))) void FakeVrClientCounts(int *inits, int *cleanups, int *type) {
  *inits = g_inits;
  *cleanups = g_cleanups;
  *type = g_last_type;
}
