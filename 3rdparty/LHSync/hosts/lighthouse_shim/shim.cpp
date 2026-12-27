// driver_lighthouse.so in LHSync's copy of SteamVR's folder (platform/driver_link.h). Monado and WiVRn load it
// as the base station driver. It loads the real one next to it, Valve's or openhouse, and hands everything through. On
// the way it starts LHSync for the session, and notes which receiver each device is on (Monado doesn't give that on).
#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <map>
#include <mutex>
#include <string>
#include <thread>

#include "openvr_driver.h"

extern char **environ;

namespace {

void Say(const char *what, const char *detail) { fprintf(stderr, "LHSync base station driver: %s%s%s\n", what, *detail ? ": " : "", detail); }

std::string RealPath(const std::string &p) {
  char buf[PATH_MAX];
  return realpath(p.c_str(), buf) ? buf : "";
}
std::string Dir(const std::string &p) { return p.substr(0, p.rfind('/')); }

// This file as it was opened (in the copy of SteamVR's folder).
std::string Self() {
  Dl_info i;
  return dladdr((void *)&Self, &i) && i.dli_fname && strchr(i.dli_fname, '/') ? i.dli_fname : "";
}

// ---- The receivers, for lhsync-monado: {"LHR-…": "<receiver>"}

class Receivers {
 public:
  Receivers() {
    const char *dir = getenv("XDG_RUNTIME_DIR");
    if (dir && *dir == '/') path_ = std::string(dir) + "/lhsync-receivers.json";
    Clear();
  }
  void Clear() {
    std::lock_guard<std::mutex> g(m_);
    serial_.clear(), receiver_.clear();
    if (!path_.empty()) unlink(path_.c_str());
  }
  void Serial(vr::PropertyContainerHandle_t c, const std::string &s) { Set(serial_, c, s); }
  void Receiver(vr::PropertyContainerHandle_t c, const std::string &s) { Set(receiver_, c, s); }

 private:
  using Texts = std::map<vr::PropertyContainerHandle_t, std::string>;
  static bool Plain(const std::string &s) {
    if (s.empty() || s.size() > 100) return false;
    for (unsigned char c : s)
      if (c < 0x20 || c > 0x7e || c == '"' || c == '\\') return false;
    return true;
  }
  void Set(Texts &where, vr::PropertyContainerHandle_t c, const std::string &s) {
    std::lock_guard<std::mutex> g(m_);
    if (!Plain(s) || path_.empty()) return;
    std::string &old = where[c];
    if (old == s) return;
    old = s;
    std::string text = "{";
    for (const auto &r : receiver_)
      if (auto i = serial_.find(r.first); i != serial_.end())
        text += std::string(text.size() > 1 ? ", " : "") + "\"" + i->second + "\": \"" + r.second + "\"";
    text += "}\n";
    if (text.size() < 5) return;
    const std::string next = path_ + ".new";
    int fd = open(next.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (fd < 0) return;
    const bool ok = write(fd, text.data(), text.size()) == (ssize_t)text.size();
    close(fd);
    if (!ok || rename(next.c_str(), path_.c_str())) unlink(next.c_str());
  }

  std::mutex m_;
  std::string path_;
  Texts serial_, receiver_;
};
Receivers &Notes() {
  static Receivers *r = new Receivers;  // (the driver's threads may outlast this library's statics)
  return *r;
}
thread_local const char *t_adding = nullptr;  // the device this thread is adding: it's activated meanwhile

// ---- What the driver gets in place of the host's: the same, with a look at two calls

class Properties : public vr::IVRProperties {
 public:
  vr::IVRProperties *to = nullptr;
  vr::ETrackedPropertyError ReadPropertyBatch(vr::PropertyContainerHandle_t c, vr::PropertyRead_t *b, uint32_t n) override {
    return to->ReadPropertyBatch(c, b, n);
  }
  vr::ETrackedPropertyError WritePropertyBatch(vr::PropertyContainerHandle_t c, vr::PropertyWrite_t *b, uint32_t n) override {
    if (t_adding) Notes().Serial(c, t_adding);
    for (uint32_t i = 0; b && i < n; i++) {
      if (b[i].writeType != vr::PropertyWrite_Set || b[i].unTag != vr::k_unStringPropertyTag || !b[i].pvBuffer) continue;
      const char *s = (const char *)b[i].pvBuffer;
      if (b[i].prop == vr::Prop_ConnectedWirelessDongle_String) Notes().Receiver(c, std::string(s, strnlen(s, b[i].unBufferSize)));
      else if (b[i].prop == vr::Prop_SerialNumber_String && !t_adding) Notes().Serial(c, std::string(s, strnlen(s, b[i].unBufferSize)));
    }
    return to->WritePropertyBatch(c, b, n);
  }
  const char *GetPropErrorNameFromEnum(vr::ETrackedPropertyError e) override { return to->GetPropErrorNameFromEnum(e); }
  vr::PropertyContainerHandle_t TrackedDeviceToPropertyContainer(vr::TrackedDeviceIndex_t i) override {
    return to->TrackedDeviceToPropertyContainer(i);
  }
};

class Host : public vr::IVRServerDriverHost {
 public:
  vr::IVRServerDriverHost *to = nullptr;
  bool TrackedDeviceAdded(const char *serial, vr::ETrackedDeviceClass c, vr::ITrackedDeviceServerDriver *d) override {
    const char *before = t_adding;
    t_adding = serial;
    const bool ok = to->TrackedDeviceAdded(serial, c, d);
    t_adding = before;
    return ok;
  }
  void TrackedDevicePoseUpdated(uint32_t i, const vr::DriverPose_t &p, uint32_t n) override { to->TrackedDevicePoseUpdated(i, p, n); }
  void VsyncEvent(double t) override { to->VsyncEvent(t); }
  void VendorSpecificEvent(uint32_t i, vr::EVREventType t, const vr::VREvent_Data_t &d, double at) override { to->VendorSpecificEvent(i, t, d, at); }
  bool IsExiting() override { return to->IsExiting(); }
  bool PollNextEvent(vr::VREvent_t *e, uint32_t n) override { return to->PollNextEvent(e, n); }
  void GetRawTrackedDevicePoses(float t, vr::TrackedDevicePose_t *p, uint32_t n) override { to->GetRawTrackedDevicePoses(t, p, n); }
  void RequestRestart(const char *why, const char *exe, const char *args, const char *dir) override { to->RequestRestart(why, exe, args, dir); }
  uint32_t GetFrameTimings(vr::Compositor_FrameTiming *t, uint32_t n) override { return to->GetFrameTimings(t, n); }
  void SetDisplayEyeToHead(uint32_t i, const vr::HmdMatrix34_t &l, const vr::HmdMatrix34_t &r) override { to->SetDisplayEyeToHead(i, l, r); }
  void SetDisplayProjectionRaw(uint32_t i, const vr::HmdRect2_t &l, const vr::HmdRect2_t &r) override { to->SetDisplayProjectionRaw(i, l, r); }
  void SetRecommendedRenderTargetSize(uint32_t i, uint32_t w, uint32_t h) override { to->SetRecommendedRenderTargetSize(i, w, h); }
};

class Context : public vr::IVRDriverContext {
 public:
  vr::IVRDriverContext *to = nullptr;
  void *GetGenericInterface(const char *version, vr::EVRInitError *e) override {
    void *p = to->GetGenericInterface(version, e);
    if (!p || !version) return p;
    if (!strcmp(version, vr::IVRProperties_Version)) return properties_.to = (vr::IVRProperties *)p, &properties_;
    if (!strcmp(version, vr::IVRServerDriverHost_Version)) return host_.to = (vr::IVRServerDriverHost *)p, &host_;
    return p;
  }
  vr::DriverHandle_t GetDriverHandle() override { return to->GetDriverHandle(); }

 private:
  Properties properties_;
  Host host_;
};

// lhsync-monado, next to this file's own place: one that runs already makes this one end.
void StartLhsync() {
  const std::string exe = Dir(RealPath(Self())) + "/lhsync-monado";
  if (access(exe.c_str(), X_OK)) return Say("no lhsync-monado", exe.c_str());
  char *argv[] = {(char *)exe.c_str(), (char *)"--until-gone", nullptr};
  posix_spawn_file_actions_t files;
  posix_spawn_file_actions_init(&files);
  posix_spawn_file_actions_addopen(&files, 0, "/dev/null", O_RDONLY, 0);
  // (glibc 2.34 and later: looked up at run time, so this still builds and loads on older glibc)
  using CloseFrom = int (*)(posix_spawn_file_actions_t *, int);
  static const auto closefrom = (CloseFrom)dlsym(RTLD_DEFAULT, "posix_spawn_file_actions_addclosefrom_np");
  if (closefrom) closefrom(&files, 3);
  posix_spawnattr_t attr;
  posix_spawnattr_init(&attr);
  sigset_t all, none;
  sigfillset(&all), sigemptyset(&none);
  posix_spawnattr_setsigdefault(&attr, &all), posix_spawnattr_setsigmask(&attr, &none);
  // (a session of its own: WiVRn ends its server with the whole process group)
  posix_spawnattr_setflags(&attr, POSIX_SPAWN_SETSID | POSIX_SPAWN_SETSIGDEF | POSIX_SPAWN_SETSIGMASK);
  pid_t pid = 0;
  const int r = posix_spawn(&pid, exe.c_str(), &files, &attr, argv, environ);
  posix_spawnattr_destroy(&attr);
  posix_spawn_file_actions_destroy(&files);
  if (r) return Say("can't start lhsync-monado", strerror(r));
  std::thread([pid] { while (waitpid(pid, nullptr, 0) < 0 && errno == EINTR) {} }).detach();
}

class Provider : public vr::IServerTrackedDeviceProvider {
 public:
  vr::IServerTrackedDeviceProvider *to = nullptr;
  vr::EVRInitError Init(vr::IVRDriverContext *c) override {
    Notes().Clear();
    context_.to = c;
    const vr::EVRInitError e = to->Init(&context_);
    if (e == vr::VRInitError_None) StartLhsync();
    return e;
  }
  void Cleanup() override { to->Cleanup(), Notes().Clear(); }
  const char *const *GetInterfaceVersions() override { return to->GetInterfaceVersions(); }
  void RunFrame() override { to->RunFrame(); }
  bool ShouldBlockStandbyMode() override { return to->ShouldBlockStandbyMode(); }
  void EnterStandby() override { to->EnterStandby(); }
  void LeaveStandby() override { to->LeaveStandby(); }

 private:
  Context context_;
};

// Links here to what came next to the real driver since lhsync-monado last made this folder. openhouse's installer
// puts Valve's driver there as driver_lighthouse.so.stock, and openhouse looks for it next to the file it was loaded
// as; without the link it would take this one for Valve's.
void AddMissingLinks(const std::string &here, const std::string &there) {
  DIR *d = opendir(there.c_str());
  if (!d) return;
  while (const dirent *e = readdir(d)) {
    const std::string name = e->d_name;
    if (name == "." || name == ".." || name == "driver_lighthouse.so") continue;
    struct stat st;
    const std::string mine = here + "/" + name;
    if (lstat(mine.c_str(), &st) && errno == ENOENT && symlink((there + "/" + name).c_str(), mine.c_str()) == 0)
      Say("linked", mine.c_str());
  }
  closedir(d);
}

using Factory = void *(*)(const char *, int *);
Factory Real() {
  static const Factory f = []() -> Factory {
    // (by its own path: it looks for its files next to it)
    const std::string self = Self(), real = RealPath(Dir(self) + "/driver_lighthouse.real.so");
    if (real.empty() || real == RealPath(self)) return Say("the base station driver isn't there", Dir(self).c_str()), nullptr;
    AddMissingLinks(Dir(self), Dir(real));
    void *lib = dlopen(real.c_str(), RTLD_LAZY);
    if (!lib) return Say("can't load the base station driver", dlerror()), nullptr;
    return (Factory)dlsym(lib, "HmdDriverFactory");
  }();
  return f;
}

}  // namespace

extern "C" __attribute__((visibility("default"))) void *HmdDriverFactory(const char *name, int *error) {
  const Factory real = Real();
  if (!real) {
    if (error) *error = vr::VRInitError_Init_FileNotFound;
    return nullptr;
  }
  void *p = real(name, error);
  if (!p || !name || strcmp(name, vr::IServerTrackedDeviceProvider_Version)) return p;
  static Provider *provider = new Provider;
  provider->to = (vr::IServerTrackedDeviceProvider *)p;
  return provider;
}
