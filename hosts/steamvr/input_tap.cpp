#include "hosts/steamvr/input_tap.h"

#include <atomic>
#include <cstring>
#include <mutex>

#include "hosts/steamvr/vtable_slot.h"

namespace lhsync {

namespace {

constexpr int kSlots = 4;        // CreateBooleanComponent, UpdateBooleanComponent, CreateScalarComponent,
                                 // UpdateScalarComponent
constexpr int kBuckets = 4096;   // hash buckets, a power of two
constexpr int kBucketShift = 52; // 64 - log2(kBuckets)

const char *const kPaths[InputTap::kFieldCount] = {
    "/input/system/click",    "/input/a/click",        "/input/b/click",        "/input/trigger/click",
    "/input/trigger/value",   "/input/grip/value",     "/input/grip/force",     "/input/thumbstick/x",
    "/input/thumbstick/y",    "/input/thumbstick/click", "/input/trackpad/x",   "/input/trackpad/y",
    "/input/trackpad/force",  "/input/trackpad/touch", "/input/trackpad/click",
};

using CreateBoolFn = vr::EVRInputError (*)(void *self, vr::PropertyContainerHandle_t container, const char *name,
                                           vr::VRInputComponentHandle_t *handle);
using UpdateBoolFn = vr::EVRInputError (*)(void *self, vr::VRInputComponentHandle_t handle, bool value, double offset);
using CreateScalarFn = vr::EVRInputError (*)(void *self, vr::PropertyContainerHandle_t container, const char *name,
                                             vr::VRInputComponentHandle_t *handle, vr::EVRScalarType type,
                                             vr::EVRScalarUnits units);
using UpdateScalarFn = vr::EVRInputError (*)(void *self, vr::VRInputComponentHandle_t handle, float value,
                                             double offset);

struct Component {
  std::atomic<uint64_t> container{0};
  std::atomic<int> field{0};
  std::atomic<float> value{0};
};

// Process-wide state of the tap, reached by the detours without an object; the table outlives Remove.
struct TapState {
  std::atomic<bool> taken{false};   // an Install holds the tap
  std::atomic<bool> stuck{false};   // a detour stays in a slot another party changed after Install
  std::atomic<bool> record{false};  // creates and updates enter the table
  std::atomic<void *> original[InputTap::kMaxObjects][kSlots];
  void **vtable[InputTap::kMaxObjects] = {};  // the tapped vtables; nullptr: unused
  std::mutex m;                               // table writes
  Component comp[InputTap::kMaxComponents];
  std::atomic<int> count{0};
  std::atomic<uint64_t> key[kBuckets];        // component handle; 0: empty bucket
  std::atomic<int> index[kBuckets];           // index into comp
  std::atomic<uint64_t> updates{0};
};

TapState g_in;

int Bucket(uint64_t handle) { return (int)((handle * 0x9E3779B97F4A7C15ull) >> kBucketShift); }

// The component of a handle; nullptr when the table holds none.
Component *Find(uint64_t handle) {
  if (!handle) return nullptr;
  for (int b = Bucket(handle), n = 0; n < kBuckets; b = (b + 1) & (kBuckets - 1), n++) {
    uint64_t k = g_in.key[b].load(std::memory_order_acquire);
    if (k == handle) return &g_in.comp[g_in.index[b].load(std::memory_order_relaxed)];
    if (k == 0) return nullptr;
  }
  return nullptr;
}

void Record(uint64_t container, const char *name, uint64_t handle) {
  if (!name || !handle) return;
  int field = -1;
  for (int f = 0; f < InputTap::kFieldCount; f++)
    if (!std::strcmp(name, kPaths[f])) field = f;
  if (field < 0) return;
  std::lock_guard<std::mutex> g(g_in.m);
  if (Component *c = Find(handle)) {
    c->container.store(container, std::memory_order_relaxed);
    c->field.store(field, std::memory_order_relaxed);
    return;
  }
  int n = g_in.count.load(std::memory_order_relaxed);
  if (n >= InputTap::kMaxComponents) return;
  Component &c = g_in.comp[n];
  c.container.store(container, std::memory_order_relaxed);
  c.field.store(field, std::memory_order_relaxed);
  c.value.store(0, std::memory_order_relaxed);
  int b = Bucket(handle);
  while (g_in.key[b].load(std::memory_order_relaxed) != 0) b = (b + 1) & (kBuckets - 1);
  g_in.index[b].store(n, std::memory_order_relaxed);
  g_in.count.store(n + 1, std::memory_order_release);
  g_in.key[b].store(handle, std::memory_order_release);
}

void Store(uint64_t handle, float value) {
  g_in.updates.fetch_add(1, std::memory_order_relaxed);
  if (Component *c = Find(handle)) c->value.store(value, std::memory_order_relaxed);
}

template <int V>
vr::EVRInputError CreateBool(void *self, vr::PropertyContainerHandle_t container, const char *name,
                             vr::VRInputComponentHandle_t *handle) {
  auto original = (CreateBoolFn)g_in.original[V][0].load(std::memory_order_acquire);
  vr::EVRInputError r = original(self, container, name, handle);
  if (r == vr::VRInputError_None && handle && g_in.record.load(std::memory_order_relaxed))
    Record(container, name, *handle);
  return r;
}

template <int V>
vr::EVRInputError UpdateBool(void *self, vr::VRInputComponentHandle_t handle, bool value, double offset) {
  auto original = (UpdateBoolFn)g_in.original[V][1].load(std::memory_order_acquire);
  vr::EVRInputError r = original(self, handle, value, offset);
  if (g_in.record.load(std::memory_order_relaxed)) Store(handle, value ? 1.f : 0.f);
  return r;
}

template <int V>
vr::EVRInputError CreateScalar(void *self, vr::PropertyContainerHandle_t container, const char *name,
                               vr::VRInputComponentHandle_t *handle, vr::EVRScalarType type,
                               vr::EVRScalarUnits units) {
  auto original = (CreateScalarFn)g_in.original[V][2].load(std::memory_order_acquire);
  vr::EVRInputError r = original(self, container, name, handle, type, units);
  if (r == vr::VRInputError_None && handle && g_in.record.load(std::memory_order_relaxed))
    Record(container, name, *handle);
  return r;
}

template <int V>
vr::EVRInputError UpdateScalar(void *self, vr::VRInputComponentHandle_t handle, float value, double offset) {
  auto original = (UpdateScalarFn)g_in.original[V][3].load(std::memory_order_acquire);
  vr::EVRInputError r = original(self, handle, value, offset);
  if (g_in.record.load(std::memory_order_relaxed)) Store(handle, value);
  return r;
}

void *const kDetours[InputTap::kMaxObjects][kSlots] = {
    {(void *)&CreateBool<0>, (void *)&UpdateBool<0>, (void *)&CreateScalar<0>, (void *)&UpdateScalar<0>},
    {(void *)&CreateBool<1>, (void *)&UpdateBool<1>, (void *)&CreateScalar<1>, (void *)&UpdateScalar<1>},
};

bool IsDetour(void *p) {
  for (auto &row : kDetours)
    for (void *d : row)
      if (p == d) return true;
  return false;
}

// Puts the detours of vtable v into its slots. false: *error holds why, and the slots hold what they held.
bool Swap(int v, void **vtable, std::string *error) {
  for (int i = 0; i < kSlots; i++) {
    void *current = *(void *volatile *)&vtable[i];
    if (!current) *error = "a slot holds no function";
    else if (IsDetour(current)) *error = "a slot holds a detour already";
    else {
      g_in.original[v][i].store(current, std::memory_order_release);
      if (ExchangeSlot(&vtable[i], current, kDetours[v][i], error)) continue;
    }
    for (int j = 0; j < i; j++) {
      std::string ignored;
      if (!ExchangeSlot(&vtable[j], kDetours[v][j], g_in.original[v][j].load(), &ignored)) g_in.stuck.store(true);
    }
    return false;
  }
  return true;
}

}  // namespace

const char *InputTap::FieldPath(Field f) { return f >= 0 && f < kFieldCount ? kPaths[f] : ""; }

InputTap::~InputTap() { Remove(); }

bool InputTap::Install(void *const *objects, int count) {
  if (owner_) {
    reason_ = "installed already";
    return false;
  }
  void **vtables[kMaxObjects] = {};
  int n = 0;
  for (int i = 0; objects && i < count && n < kMaxObjects; i++) {
    if (!objects[i]) continue;
    void **vt = *(void ***)objects[i];
    bool listed = false;
    for (int j = 0; j < n; j++) listed = listed || vtables[j] == vt;
    if (vt && !listed) vtables[n++] = vt;
  }
  if (n == 0) {
    reason_ = "no IVRDriverInput interface";
    return false;
  }
  if (g_in.stuck.load()) {
    reason_ = "a detour stays in a slot another party changed";
    return false;
  }
  bool expected = false;
  if (!g_in.taken.compare_exchange_strong(expected, true)) {
    reason_ = "another tap is installed in this process";
    return false;
  }
  std::string error;
  if (!PinModule((void *)&Record, &error)) {
    g_in.taken.store(false);
    reason_ = error;
    return false;
  }
  for (int v = 0; v < n; v++) {
    if (Swap(v, vtables[v], &error)) {
      g_in.vtable[v] = vtables[v];
      continue;
    }
    for (int u = 0; u < v; u++) {
      for (int i = 0; i < kSlots; i++) {
        std::string ignored;
        if (!ExchangeSlot(&g_in.vtable[u][i], kDetours[u][i], g_in.original[u][i].load(), &ignored))
          g_in.stuck.store(true);
      }
      g_in.vtable[u] = nullptr;
    }
    g_in.taken.store(false);
    reason_ = error;
    return false;
  }
  g_in.record.store(true, std::memory_order_release);
  owner_ = true;
  reason_.clear();
  return true;
}

void InputTap::Remove() {
  if (!owner_) return;
  g_in.record.store(false, std::memory_order_release);
  bool left = false;
  for (int v = 0; v < kMaxObjects; v++) {
    void **vt = g_in.vtable[v];
    if (!vt) continue;
    for (int i = 0; i < kSlots; i++) {
      std::string error;
      bool restored = *(void *volatile *)&vt[i] == kDetours[v][i] &&
                      ExchangeSlot(&vt[i], kDetours[v][i], g_in.original[v][i].load(), &error);
      if (!restored) left = true;
    }
    g_in.vtable[v] = nullptr;
  }
  if (left) {
    g_in.stuck.store(true);
    reason_ = "a slot was changed by another party; its detour passes calls on unchanged";
  } else {
    reason_.clear();
  }
  g_in.taken.store(false);
  owner_ = false;
}

bool InputTap::Read(uint64_t container, Values *out) {
  Values v;
  int n = g_in.count.load(std::memory_order_acquire);
  for (int i = 0; i < n; i++) {
    const Component &c = g_in.comp[i];
    if (c.container.load(std::memory_order_relaxed) != container) continue;
    int f = c.field.load(std::memory_order_relaxed);
    v.have |= 1u << f;
    v.v[f] = c.value.load(std::memory_order_relaxed);
  }
  if (!v.have) return false;
  if (out) *out = v;
  return true;
}

uint64_t InputTap::updates() { return g_in.updates.load(std::memory_order_relaxed); }

int InputTap::components() { return g_in.count.load(std::memory_order_relaxed); }

}  // namespace lhsync
