// XrApi: the OpenXR calls of the Monado host.
#pragma once
#include <time.h>

#include <memory>
#include <string>

#define XR_USE_TIMESPEC
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>
#include <openxr/XR_MNDX_xdev_space.h>

namespace lhsync {
namespace monado {

class XrApi {
 public:
  virtual ~XrApi() = default;
  // xrCreateInstance.
  virtual XrResult CreateInstance(const XrInstanceCreateInfo *info, XrInstance *instance) = 0;
  virtual XrResult DestroyInstance(XrInstance instance) = 0;
  virtual XrResult GetInstanceProperties(XrInstance instance, XrInstanceProperties *props) = 0;
  virtual XrResult GetSystem(XrInstance instance, const XrSystemGetInfo *info, XrSystemId *system) = 0;
  virtual XrResult CreateSession(XrInstance instance, const XrSessionCreateInfo *info, XrSession *session) = 0;
  virtual XrResult DestroySession(XrSession session) = 0;
  virtual XrResult PollEvent(XrInstance instance, XrEventDataBuffer *event) = 0;
  virtual XrResult BeginSession(XrSession session, const XrSessionBeginInfo *info) = 0;
  virtual XrResult EndSession(XrSession session) = 0;
  virtual XrResult CreateReferenceSpace(XrSession session, const XrReferenceSpaceCreateInfo *info,
                                        XrSpace *space) = 0;
  virtual XrResult DestroySpace(XrSpace space) = 0;
  virtual XrResult LocateSpace(XrSpace space, XrSpace base, XrTime time, XrSpaceLocation *location) = 0;
  virtual XrResult ConvertTimespecTimeToTime(XrInstance instance, const struct timespec *ts, XrTime *time) = 0;
  virtual XrResult CreateXDevList(XrSession session, const XrCreateXDevListInfoMNDX *info,
                                  XrXDevListMNDX *list) = 0;
  virtual XrResult GetXDevListGenerationNumber(XrXDevListMNDX list, uint64_t *generation) = 0;
  virtual XrResult EnumerateXDevs(XrXDevListMNDX list, uint32_t capacity, uint32_t *count, XrXDevIdMNDX *ids) = 0;
  virtual XrResult GetXDevProperties(XrXDevListMNDX list, const XrGetXDevInfoMNDX *info,
                                     XrXDevPropertiesMNDX *props) = 0;
  virtual XrResult DestroyXDevList(XrXDevListMNDX list) = 0;
  virtual XrResult CreateXDevSpace(XrSession session, const XrCreateXDevSpaceInfoMNDX *info, XrSpace *space) = 0;
};

// Opens the OpenXR loader (libopenxr_loader.so.1, then libopenxr_loader.so). nullptr: *error holds the reason.
std::unique_ptr<XrApi> LoadXrApi(std::string *error);

}  // namespace monado
}  // namespace lhsync
