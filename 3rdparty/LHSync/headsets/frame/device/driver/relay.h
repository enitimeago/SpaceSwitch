// Relay: the hand controllers of the paired PC as two controllers of the SteamVR on the headset. lhsyncd hands over
// the PC's relay lines on a stream socket.
#pragma once
#include <atomic>
#include <cstdint>
#include <mutex>
#include <thread>

#include "openvr_driver.h"

namespace lhsync {

class Relay {
 public:
  static constexpr int kHands = 2;
  static constexpr double kStaleS = 1.5;        // s without a line of a hand: the hand is released
  static constexpr double kHeadFreshS = 0.25;   // s, the PC's head pose is used for the alignment up to this age
  static constexpr double kStillAlignS = 0.3;   // s the head is still before the first alignment
  static constexpr double kForceAlignS = 3.0;   // s of waiting for a still head; the alignment is then taken anyway
  static constexpr double kStillRealignS = 1.0; // s the head is still before a changed alignment is taken
  static constexpr double kRealignM = 0.15;     // m, change of the alignment that is taken
  static constexpr double kRealignDeg = 7.0;    // deg, the same for its rotation
  static constexpr double kStillMps = 0.15;     // m/s, the head is still below this speed ...
  static constexpr double kStillDps = 5.0;      // deg/s, ... and this turn rate
  static constexpr double kGapS = 1.0;          // s without any line: the alignment is measured again
  static constexpr double kStillStepS = 0.005;  // s, shortest time between the two poses of a speed
  static constexpr double kAddRetryS = 5.0;     // s from a failed TrackedDeviceAdded to the next

  Relay();
  ~Relay();  // Stop()
  Relay(const Relay &) = delete;
  Relay &operator=(const Relay &) = delete;

  // Ends the reader thread.
  void Stop();
  // Takes a connection of lhsyncd (the first call starts the reader thread); the lines of an earlier connection end.
  void Attach(int fd);
  // vrserver's thread: adds a controller at the first line of its hand, then posts its pose and inputs.
  void RunFrame();

 private:
  struct Sample {
    bool have = false;   // a line of the hand arrived and no release line after it
    double rx = 0;       // s, arrival
    double p[3] = {0, 0, 0}, q[4] = {1, 0, 0, 0};  // pose in the space of the PC runtime's HMD poses
    uint32_t buttons = 0;
    float trigger = 0, grip = 0, stick_x = 0, stick_y = 0, pad_x = 0, pad_y = 0, battery = -1;
  };
  struct Head {
    bool have = false;
    double rx = 0;
    double p[3] = {0, 0, 0}, q[4] = {1, 0, 0, 0};
  };

  class Device final : public vr::ITrackedDeviceServerDriver {
   public:
    explicit Device(int hand);
    vr::EVRInitError Activate(uint32_t id) override;
    void Deactivate() override;
    void EnterStandby() override {}
    void *GetComponent(const char *) override { return nullptr; }
    void DebugRequest(const char *, char *response, uint32_t size) override;
    vr::DriverPose_t GetPose() override { return pose_; }
    const char *Serial() const;
    // live: the sample is fresh and placed. wp, wq: its pose in the headset's space. held: buttons that were down in a
    // line since the last frame.
    void Tick(const Sample &s, bool live, const double wp[3], const double wq[4], uint32_t held, double now);

   private:
    void SetRole(bool claim);
    void Release();
    void Bool(vr::VRInputComponentHandle_t h, bool v);
    void Scalar(vr::VRInputComponentHandle_t h, float v);

    int hand_;
    uint32_t index_ = vr::k_unTrackedDeviceIndexInvalid;
    vr::PropertyContainerHandle_t container_ = vr::k_ulInvalidPropertyContainer;
    vr::VRInputComponentHandle_t system_click_ = 0, system_touch_ = 0, a_click_ = 0, a_touch_ = 0, b_click_ = 0,
                                 b_touch_ = 0;
    vr::VRInputComponentHandle_t trigger_value_ = 0, trigger_click_ = 0, trigger_touch_ = 0;
    vr::VRInputComponentHandle_t grip_value_ = 0, grip_click_ = 0, grip_touch_ = 0;
    vr::VRInputComponentHandle_t stick_x_ = 0, stick_y_ = 0, stick_click_ = 0, stick_touch_ = 0;
    vr::VRInputComponentHandle_t pad_x_ = 0, pad_y_ = 0, pad_touch_ = 0, pad_click_ = 0;
    vr::VRInputComponentHandle_t aim_ = 0, haptic_ = 0;
    vr::DriverPose_t pose_{};
    bool live_ = false;       // the last Tick posted a tracked pose
    bool claiming_ = false;   // the device asks for its hand
    double posted_ = -1e18;   // s, last pose post while not live
    float battery_ = -2;      // last level written; -2 none
    bool charging_ = false;
  };

  void Serve();
  void Line(const char *line, double now);
  void ReleaseAll();

  std::mutex start_m_;                    // thread_ and run_
  std::thread thread_;
  std::atomic<bool> run_{false};
  std::atomic<int> pending_fd_{-1};       // a connection Attach handed over, not yet read
  std::atomic<bool> connected_{false};    // the reader holds a connection
  std::atomic<bool> realign_{false};      // lines came back after kGapS without one
  std::atomic<uint32_t> held_[kHands];    // buttons down in a line since the last frame
  std::mutex m_;                          // samples
  Sample hand_[kHands];
  Head head_;
  double last_line_ = -1e18;              // reader: s, arrival of the last line

  // RunFrame.
  bool added_[kHands] = {false, false};   // TrackedDeviceAdded succeeded
  double add_at_[kHands] = {0, 0};        // s, no TrackedDeviceAdded before it
  bool xf_valid_ = false;                 // the alignment (PC space to headset space) is measured
  double xf_q_[4] = {1, 0, 0, 0}, xf_p_[3] = {0, 0, 0};
  bool hmd_prev_ = false;
  double hmd_prev_t_ = 0, hmd_prev_q_[4] = {1, 0, 0, 0}, hmd_prev_p_[3] = {0, 0, 0};
  double still_since_ = 0;                // s, start of the head's stillness; 0: moving
  double wait_since_ = 0;                 // s, start of the wait for a still head; 0: not waiting
  Device devices_[kHands];
};

}  // namespace lhsync
