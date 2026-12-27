// Controller relay: the host's hand controllers, sent to the headset part as relay lines of the link.
#pragma once
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <thread>

#include "core/engine/transform.h"
#include "service/headset_link.h"
#include "service/host.h"

namespace lhsync {

class ControllerRelay {
 public:
  static constexpr double kEveryS = 0.008;    // s, shortest time between two lines of a hand
  static constexpr double kFreshS = 0.1;      // s, a pose older than this is not sent
  static constexpr double kReleaseS = 0.4;    // s without a line of a hand until its release line

  // host and link outlive the relay.
  ControllerRelay(Host &host, HeadsetLink &link);
  ~ControllerRelay();  // Stop()
  ControllerRelay(const ControllerRelay &) = delete;
  ControllerRelay &operator=(const ControllerRelay &) = delete;

  // Ends the relay's thread.
  void Stop();

  // true: lines are sent while the link's part takes them; the first true starts the relay's thread, which waits
  // without a timer while not active. One thread calls it.
  void SetActive(bool on);
  // The transform of the lighthouse devices, each worker tick.
  void SetTransform(const Transform &x);
  // The host's poses, on the pose threads.
  void OnHeadPose(const Quat &q, V3 p);
  void OnDevicePose(int device, V3 p, const Quat &q);

  // Hands the part holds: a line of the hand went out and no release line after it.
  int hands() const { return hands_.load(std::memory_order_relaxed); }
  // Relay lines written since Start.
  uint64_t lines() const { return lines_.load(std::memory_order_relaxed); }

 private:
  struct Pose {
    int device = -1;
    double rx = -1e18;  // s, service clock at arrival
    uint64_t n = 0;     // poses stored
    V3 p;
    Quat q;
  };

  void Loop();

  Host &host_;
  HeadsetLink &link_;
  std::thread th_;
  std::atomic<bool> run_{false}, active_{false};
  std::atomic<int> hand_device_[2];
  std::atomic<int> hands_{0};
  std::atomic<uint64_t> lines_{0};
  std::atomic<double> notified_{-1e18};  // s, service clock of the last wake

  std::mutex m_;
  std::condition_variable cv_;
  bool wake_ = false;
  Pose hand_[2];
  Pose head_;
  Transform x_;
};

}  // namespace lhsync
