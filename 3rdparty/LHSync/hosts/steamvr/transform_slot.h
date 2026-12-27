// TransformSlot: the transform and the hide flag the service's worker writes (Host::Apply, 20 Hz) and vrserver's pose
// threads read.
#pragma once
#include "core/engine/transform.h"
#include "hosts/steamvr/seq_buffer.h"

namespace lhsync {

class TransformSlot {
 public:
  struct Value {
    Transform x;        // raw lighthouse space -> headset space
    bool hide = false;  // lighthouse controllers and trackers are hidden while x.active is false
  };

  // Worker thread.
  void Write(const Transform &x, bool hide) {
    const double v[kN] = {x.active ? 1.0 : 0.0, x.q.w, x.q.x, x.q.y, x.q.z, x.t.x, x.t.y, x.t.z, hide ? 1.0 : 0.0};
    buf_.Write(v);
  }

  // Any thread. Before the first Write: inactive transform, hide false.
  Value Read() const {
    double v[kN];
    Value out;
    if (!buf_.Read(v)) return out;
    out.x.active = v[0] != 0;
    out.x.q = Quat{v[1], v[2], v[3], v[4]};
    out.x.t = V3{v[5], v[6], v[7]};
    out.hide = v[8] != 0;
    return out;
  }

 private:
  static constexpr int kN = 9;
  SeqBuffer<kN> buf_;
};

}  // namespace lhsync
