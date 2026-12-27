// Input reports of receivers with USB vendor id 28de: the IMU samples they carry.
#pragma once
#include <cstddef>
#include <cstdint>

#include "core/gravity/imu.h"

namespace lhsync {

// The samples of report r (n bytes, report id first) into out[0..1], each with arrival time arrival.
int DecodeReceiverReport(const uint8_t *r, size_t n, double arrival, ImuSample out[2]);

}  // namespace lhsync
