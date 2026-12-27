// MonadoApi: the libmonado calls of the Monado host.
#pragma once
#include <memory>
#include <string>

#include "third_party/monado/monado.h"

namespace lhsync {
namespace monado {

class MonadoApi {
 public:
  virtual ~MonadoApi() = default;
  // mnd_root_create. true when connected afterwards.
  virtual bool Connect() = 0;
  // mnd_root_destroy.
  virtual void Disconnect() = 0;
  // Whether the runtime still answers on this connection (mnd_root_update_client_list). The device and origin lists
  // are read from memory and stay after the runtime has ended; the offsets are calls to it.
  virtual bool Alive() = 0;
  virtual mnd_result_t DeviceCount(uint32_t *count) = 0;
  virtual mnd_result_t DeviceInfo(uint32_t index, uint32_t *id, const char **name) = 0;
  virtual mnd_result_t DeviceString(uint32_t index, mnd_property_t prop, const char **value) = 0;
  virtual mnd_result_t DeviceU32(uint32_t index, mnd_property_t prop, uint32_t *value) = 0;
  virtual mnd_result_t DeviceFromRole(const char *role, int32_t *index) = 0;
  virtual mnd_result_t ReferenceSpaceOffset(mnd_reference_space_type_t type, mnd_pose_t *offset) = 0;
  virtual mnd_result_t TrackingOriginCount(uint32_t *count) = 0;
  virtual mnd_result_t TrackingOriginName(uint32_t origin, const char **name) = 0;
  virtual mnd_result_t TrackingOriginOffset(uint32_t origin, mnd_pose_t *offset) = 0;
  virtual mnd_result_t SetTrackingOriginOffset(uint32_t origin, const mnd_pose_t *offset) = 0;
};

// Opens libmonado at path (dlopen).
std::unique_ptr<MonadoApi> LoadMonadoApi(const std::string &path, std::string *error);

}  // namespace monado
}  // namespace lhsync
