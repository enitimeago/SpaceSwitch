// Headset clock (CLOCK_MONOTONIC, s) to PC clock (s): a line fitted to one sample per 10 s of headset time.
#pragma once
#include <map>

namespace lhsync {

class ClockSync {
 public:
  // Arrival sample: a line stamped hs on the headset arrived at pc.
  void AddArrival(double pc, double hs);
  // Round trip: sent at pc_send, answered with headset time hs, received at pc_recv.
  void AddPing(double pc_send, double pc_recv, double hs);
  // PC time of headset time hs.
  bool Map(double hs, double &pc);
  double rtt() const { return rtt_; }  // s
  void Clear() {
    env_.clear();
    has_ = false;
    dirty_ = false;
    rtt_ = 0;
  }

 private:
  struct E {
    double hs, d, rtt;
  };
  std::map<long long, E> env_;
  double a_ = 0, b_ = 0, x0_ = 0, rtt_ = 0;
  bool has_ = false, dirty_ = false;
  void Fit();
};

}  // namespace lhsync
