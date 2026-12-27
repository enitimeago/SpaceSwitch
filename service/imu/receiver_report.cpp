#include "service/imu/receiver_report.h"

namespace lhsync {

int DecodeReceiverReport(const uint8_t *r, size_t n, double arrival, ImuSample out[2]) {
  if (!r || n < 2 || (r[0] != 0x23 && r[0] != 0x24)) return 0;
  int count = 0;
  const size_t offsets[2] = {1, 30};
  for (size_t off : offsets) {
    if (off == 30 && r[0] != 0x24) break;
    if (off + 3 > n) break;
    const uint8_t *p = r + off;
    size_t size = p[1];
    if (size < 15 || off + 3 + size - 1 > n) continue;
    const uint8_t *pay = p + 3;
    if (!(pay[0] & 0x80) || pay[0] == 0xE2) continue;  // 0x80: IMU sample; 0xE2: heartbeat
    ImuSample &s = out[count++];
    int16_t v[6];
    for (int i = 0; i < 6; i++) v[i] = (int16_t)(pay[2 + 2 * i] | (pay[3 + 2 * i] << 8));
    s.arrival = arrival;
    s.tick = (uint32_t)p[0] << 24 | (uint32_t)p[2] << 16 | (uint32_t)pay[1] << 8;
    for (int i = 0; i < 3; i++) {
      s.acc[i] = v[i];
      s.gyro[i] = v[3 + i];
    }
  }
  return count;
}

}  // namespace lhsync
