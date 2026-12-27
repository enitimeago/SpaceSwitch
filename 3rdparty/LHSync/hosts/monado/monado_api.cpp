#include "hosts/monado/monado_api.h"

#include <dlfcn.h>

namespace lhsync {
namespace monado {

namespace {

#define LHSYNC_MND_FNS(X) \
  X(create, mnd_root_create) \
  X(destroy, mnd_root_destroy) \
  X(update_clients, mnd_root_update_client_list) \
  X(count, mnd_root_get_device_count) \
  X(info, mnd_root_get_device_info) \
  X(info_str, mnd_root_get_device_info_string) \
  X(info_u32, mnd_root_get_device_info_u32) \
  X(role, mnd_root_get_device_from_role) \
  X(get_ref, mnd_root_get_reference_space_offset) \
  X(origin_count, mnd_root_get_tracking_origin_count) \
  X(origin_name, mnd_root_get_tracking_origin_name) \
  X(get_origin, mnd_root_get_tracking_origin_offset) \
  X(set_origin, mnd_root_set_tracking_origin_offset)

class LibMonadoApi : public MonadoApi {
 public:
  explicit LibMonadoApi(void *lib) : lib_(lib) {}
  ~LibMonadoApi() override { Disconnect(); }

  bool Load(std::string *missing) {
#define X(field, sym)                                               \
  field##_ = reinterpret_cast<decltype(&::sym)>(dlsym(lib_, #sym)); \
  if (!field##_) {                                                  \
    *missing = #sym;                                                \
    return false;                                                   \
  }
    LHSYNC_MND_FNS(X)
#undef X
    return true;
  }

  bool Connect() override {
    if (root_) return true;
    return create_(&root_) == MND_SUCCESS && root_;
  }
  void Disconnect() override {
    if (root_) destroy_(&root_);
    root_ = nullptr;
  }
  bool Alive() override { return root_ && update_clients_(root_) == MND_SUCCESS; }
  mnd_result_t DeviceCount(uint32_t *n) override { return root_ ? count_(root_, n) : MND_ERROR_INVALID_OPERATION; }
  mnd_result_t DeviceInfo(uint32_t i, uint32_t *id, const char **name) override {
    return root_ ? info_(root_, i, id, name) : MND_ERROR_INVALID_OPERATION;
  }
  mnd_result_t DeviceString(uint32_t i, mnd_property_t p, const char **v) override {
    return root_ ? info_str_(root_, i, p, v) : MND_ERROR_INVALID_OPERATION;
  }
  mnd_result_t DeviceU32(uint32_t i, mnd_property_t p, uint32_t *v) override {
    return root_ ? info_u32_(root_, i, p, v) : MND_ERROR_INVALID_OPERATION;
  }
  mnd_result_t DeviceFromRole(const char *r, int32_t *i) override {
    return root_ ? role_(root_, r, i) : MND_ERROR_INVALID_OPERATION;
  }
  mnd_result_t ReferenceSpaceOffset(mnd_reference_space_type_t t, mnd_pose_t *o) override {
    return root_ ? get_ref_(root_, t, o) : MND_ERROR_INVALID_OPERATION;
  }
  mnd_result_t TrackingOriginCount(uint32_t *n) override {
    return root_ ? origin_count_(root_, n) : MND_ERROR_INVALID_OPERATION;
  }
  mnd_result_t TrackingOriginName(uint32_t o, const char **n) override {
    return root_ ? origin_name_(root_, o, n) : MND_ERROR_INVALID_OPERATION;
  }
  mnd_result_t TrackingOriginOffset(uint32_t o, mnd_pose_t *p) override {
    return root_ ? get_origin_(root_, o, p) : MND_ERROR_INVALID_OPERATION;
  }
  mnd_result_t SetTrackingOriginOffset(uint32_t o, const mnd_pose_t *p) override {
    return root_ ? set_origin_(root_, o, p) : MND_ERROR_INVALID_OPERATION;
  }

 private:
  void *lib_;
  mnd_root_t *root_ = nullptr;
#define X(field, sym) decltype(&::sym) field##_ = nullptr;
  LHSYNC_MND_FNS(X)
#undef X
};

}  // namespace

std::unique_ptr<MonadoApi> LoadMonadoApi(const std::string &path, std::string *error) {
  void *lib = dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
  if (!lib) {
    if (error) {
      const char *e = dlerror();
      *error = std::string("libmonado: ") + (e ? e : "dlopen failed");
    }
    return nullptr;
  }
  auto api = std::unique_ptr<LibMonadoApi>(new LibMonadoApi(lib));
  std::string missing;
  if (!api->Load(&missing)) {
    if (error) *error = "libmonado has no " + missing;
    return nullptr;
  }
  return api;
}

}  // namespace monado
}  // namespace lhsync
