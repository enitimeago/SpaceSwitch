// InputTap: the input components the drivers create and update under SteamVR, read at the first four methods of the
// IVRDriverInput objects: CreateBooleanComponent, UpdateBooleanComponent, CreateScalarComponent,
// UpdateScalarComponent.
#pragma once
#include <cstdint>
#include <string>

#include "hosts/steamvr/openvr_sdk.h"

namespace lhsync {

class InputTap {
 public:
  // The inputs the tap keeps; FieldPath gives the component path of each.
  enum Field {
    kSystemClick,
    kAClick,
    kBClick,
    kTriggerClick,
    kTriggerValue,
    kGripValue,
    kGripForce,
    kThumbstickX,
    kThumbstickY,
    kThumbstickClick,
    kTrackpadX,
    kTrackpadY,
    kTrackpadForce,
    kTrackpadTouch,
    kTrackpadClick,
    kFieldCount,
  };
  static const char *FieldPath(Field f);

  // Inputs of one property container.
  struct Values {
    uint32_t have = 0;          // bit f: a component of field f was created while the tap was installed
    float v[kFieldCount] = {};  // last value of each field; a boolean is 1 or 0
    bool Has(Field f) const { return (have >> f) & 1u; }
  };

  static constexpr int kMaxObjects = 2;
  static constexpr int kMaxComponents = 1024;  // components kept; further ones are not read

  InputTap() = default;
  ~InputTap();  // Remove()
  InputTap(const InputTap &) = delete;
  InputTap &operator=(const InputTap &) = delete;

  // Taps up to kMaxObjects IVRDriverInput objects (VRDriverContext()->GetGenericInterface), each vtable once; false:
  // reason() says what failed, and no slot is changed.
  bool Install(void *const *objects, int count);
  // Restores each slot that still holds its detour; a slot another party changed stays, and its detour passes every
  // call to the original.
  void Remove();
  bool installed() const { return owner_; }
  const std::string &reason() const { return reason_; }

  // The inputs of a property container. false: the tap saw no component of the container being created.
  static bool Read(uint64_t container, Values *out);
  // Calls of the update methods since the process started.
  static uint64_t updates();
  // Components kept.
  static int components();

 private:
  bool owner_ = false;
  std::string reason_;
};

}  // namespace lhsync
