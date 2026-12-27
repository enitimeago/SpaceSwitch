// IMU samples of lighthouse controllers and trackers, their factory calibration, and the source interface.
#pragma once
#include <cstdint>
#include <string>

#include "core/math/mat.h"
#include "core/math/vec.h"

namespace lhsync {

// One IMU sample as the device sent it.
struct ImuSample {
  double arrival = 0;  // s, service clock, when the sample was read off its receiver
  uint32_t tick = 0;   // the device's 48 MHz clock
  int16_t acc[3] = {0, 0, 0};   // accelerometer, counts, IMU axes
  int16_t gyro[3] = {0, 0, 0};  // gyroscope, counts, IMU axes
};

// A device's factory IMU calibration (the "imu" and "head" frames of its lighthouse config).
struct ImuCalibration {
  M3 head_imu;              // head frame <- IMU frame
  V3 r_head;                // the IMU's place in the head frame, m
  V3 bias;                  // accelerometer bias, m/s^2
  V3 scale{1, 1, 1};        // accelerometer scale: a = (raw - bias) * scale
};

// Parses a lighthouse device config (JSON with "imu" {plus_x, plus_z, position, acc_bias, acc_scale} and "head"
// {plus_x, plus_z, position}).
bool ParseImuCalibration(const std::string &config_json, ImuCalibration *out);

// Receives samples. Called on the source's thread.
class ImuSink {
 public:
  virtual ~ImuSink() = default;
  // source: the key of the source (ImuSource::Key).
  virtual void OnImu(const std::string &source, const ImuSample &s) = 0;
};

// A stream of IMU samples for one source key: a receiver with USB vendor id 28de (key: the receiver's serial), a slot
// of a Doorman dongle (key: "OHDG-<USB serial>/<slot>") or a source a host adds.
class ImuSource {
 public:
  virtual ~ImuSource() = default;
  virtual std::string Key() const = 0;
  // Starts the reads on the source's own thread. false when the source cannot be opened.
  virtual bool Start(ImuSink *sink) = 0;
  // Ends the reads; returns after the thread has ended.
  virtual void Stop() = 0;
  // true once the reads have ended (Stop, device removed, read error).
  virtual bool Done() const = 0;
  // Samples delivered since Start.
  virtual int64_t Samples() const = 0;
  // The calibration of the device with this serial when the source supplies it; false otherwise.
  virtual bool Calibration(const std::string &serial, ImuCalibration *out) {
    (void)serial;
    (void)out;
    return false;
  }
};

}  // namespace lhsync
