#include "service/controller_relay.h"

#include <chrono>

#include "core/link/protocol.h"
#include "platform/clock.h"

namespace lhsync {

namespace {

constexpr double kNotifyEveryS = 0.002;  // s, shortest time between two wakes from the pose threads
constexpr int kIdleWaitMs = 20;          // ms, longest wait of the loop

double Now() { return platform::MonotonicSeconds(); }

}  // namespace

ControllerRelay::ControllerRelay(Host &host, HeadsetLink &link) : host_(host), link_(link) {
  hand_device_[0] = hand_device_[1] = -1;
}

ControllerRelay::~ControllerRelay() { Stop(); }

void ControllerRelay::Stop() {
  if (!run_) return;
  {
    std::lock_guard<std::mutex> g(m_);
    run_ = false;
    active_.store(false, std::memory_order_relaxed);
    wake_ = true;
  }
  cv_.notify_one();
  if (th_.joinable()) th_.join();
}

void ControllerRelay::SetActive(bool on) {
  if (active_.load(std::memory_order_relaxed) == on) return;
  {
    std::lock_guard<std::mutex> g(m_);
    active_.store(on, std::memory_order_relaxed);
    wake_ = true;
  }
  if (on && !run_) {
    run_ = true;
    th_ = std::thread(&ControllerRelay::Loop, this);
  }
  cv_.notify_one();
}

void ControllerRelay::SetTransform(const Transform &x) {
  std::lock_guard<std::mutex> g(m_);
  x_ = x;
}

void ControllerRelay::OnHeadPose(const Quat &q, V3 p) {
  if (!active_.load(std::memory_order_relaxed)) return;
  std::lock_guard<std::mutex> g(m_);
  head_.rx = Now();
  head_.n++;
  head_.p = p;
  head_.q = q;
}

void ControllerRelay::OnDevicePose(int device, V3 p, const Quat &q) {
  if (!active_.load(std::memory_order_relaxed)) return;
  int h = hand_device_[0].load(std::memory_order_relaxed) == device   ? 0
          : hand_device_[1].load(std::memory_order_relaxed) == device ? 1
                                                                      : -1;
  if (h < 0) return;
  double now = Now();
  bool notify = now - notified_.load(std::memory_order_relaxed) >= kNotifyEveryS;
  {
    std::lock_guard<std::mutex> g(m_);
    Pose &s = hand_[h];
    s.device = device;
    s.rx = now;
    s.n++;
    s.p = p;
    s.q = q;
    if (notify) wake_ = true;
  }
  if (notify) {
    notified_.store(now, std::memory_order_relaxed);
    cv_.notify_one();
  }
}

void ControllerRelay::Loop() {
  uint64_t sent_n[2] = {0, 0};          // Pose::n of the last line of each hand
  double sent_at[2] = {-1e18, -1e18};   // s, time of the last line of each hand
  bool held[2] = {false, false};        // the part holds the hand: a line went out and no release line after it
  double head_sent = -1e18;
  while (run_) {
    Pose hand[2], head;
    Transform x;
    {
      // Not active and no hand to release: the wait ends at SetActive or Stop.
      std::unique_lock<std::mutex> lk(m_);
      if (!active_.load(std::memory_order_relaxed) && !held[0] && !held[1]) cv_.wait(lk, [&] { return wake_; });
      else cv_.wait_for(lk, std::chrono::milliseconds(kIdleWaitMs), [&] { return wake_; });
      wake_ = false;
      hand[0] = hand_[0];
      hand[1] = hand_[1];
      head = head_;
      x = x_;
    }
    if (!run_) break;
    double now = Now();
    bool active = active_.load(std::memory_order_relaxed);
    HostHand in[2];
    if (active) host_.Hands(in);
    bool due[2] = {false, false};
    for (int h = 0; h < 2; h++) {
      hand_device_[h].store(active ? in[h].device : -1, std::memory_order_relaxed);
      bool live = active && x.active && in[h].device >= 0 && in[h].inputs && hand[h].device == in[h].device &&
                  now - hand[h].rx < kFreshS;
      due[h] = live && hand[h].n != sent_n[h] && now - sent_at[h] >= kEveryS;
      if (!live && held[h] && (!active || now - sent_at[h] > kReleaseS)) {
        if (link_.SendRelay(FormatRelayRelease(h))) lines_.fetch_add(1, std::memory_order_relaxed);
        held[h] = false;
      }
    }
    if ((due[0] || due[1]) && now - head.rx < kFreshS && now - head_sent >= kEveryS) {
      if (link_.SendRelay(FormatRelayHead(head.p, head.q))) lines_.fetch_add(1, std::memory_order_relaxed);
      head_sent = now;
    }
    M3 R = ToM3(x.q);
    for (int h = 0; h < 2; h++) {
      if (!due[h]) continue;
      RelayHand r;
      r.hand = h;
      r.p = R * hand[h].p + x.t;
      r.q = x.q * hand[h].q;
      r.buttons = in[h].buttons;
      r.trigger = in[h].trigger;
      r.grip = in[h].grip;
      r.stick_x = in[h].stick_x;
      r.stick_y = in[h].stick_y;
      r.pad_x = in[h].pad_x;
      r.pad_y = in[h].pad_y;
      r.battery = in[h].battery;
      sent_n[h] = hand[h].n;
      sent_at[h] = now;
      if (link_.SendRelay(FormatRelayHand(r))) {
        lines_.fetch_add(1, std::memory_order_relaxed);
        held[h] = true;
      } else {
        held[h] = false;  // the session ended, or the part does not take the lines: its hands end with them
      }
    }
    hands_.store((held[0] ? 1 : 0) + (held[1] ? 1 : 0), std::memory_order_relaxed);
  }
}

}  // namespace lhsync
