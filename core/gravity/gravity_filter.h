// Tilt of the lighthouse space from the accelerometers of lighthouse controllers and trackers.
#pragma once
#include <atomic>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <vector>

#include "core/gravity/imu.h"
#include "core/math/mat.h"
#include "core/math/quat.h"
#include "core/math/vec.h"
#include "core/util/event.h"

namespace lhsync {

// The frame to level: lighthouse space -> reference frame as the anchor alone places it (rotation C), the frame's turn
// on top of that now (turn), and the reference frame's key.
struct GravityRef {
  bool ok = false;
  M3 C, turn;
  std::string key;
};

// One window of one device, reference frame: y = sum R a dt - (v(t1) - v(t0)) (m/s), T (s), M = sum R dt (s), spin
// (rad/s), t: start (s, pose clock).
struct GravityWindow {
  std::string dev;
  V3 y;
  double T = 0;
  M3 M;
  double spin = 0, t = 0;
};

// A device's accelerometer offset (m/s^2, IMU axes), its spread (m/s^2) and the time text of its fit.
struct GravityOffset {
  V3 o;
  double sd = 0;
  std::string when;
};

// The newest fit.
struct GravityFit {
  bool ok = false;      // a tilt to apply (held, or state 0)
  double tx = 0, tz = 0;  // tilt (rad), Tilt(tx, tz) turns gravity onto +y
  double sd = 1e9;      // spread of the tilt, deg
  double g = 0;         // |G|, m/s^2
  int devs = 0;         // devices in the filter
  int state = -1;       // 0 applied, 1 spread above the limit, 2 tilt above kMaxTilt, 3 |G| off g
  bool held = false;
};

class GravityFilter : public ImuSink {
 public:
  // t: s (window start for W lines, Process time for I lines); line: "W ..." or "I gravity ...".
  using RecordFn = std::function<void(double t, const std::string &line)>;
  // The calibration of the device with this serial, whose samples come from source. false: none.
  using CalibrationFn = std::function<bool(const std::string &serial, const std::string &source, ImuCalibration *out)>;
  // The time text stored with a kept offset.
  using TimeTextFn = std::function<std::string()>;

  // data_dir: folder of gravity.json; "" keeps no file. events may be null.
  GravityFilter(std::string data_dir, EventSink *events);

  void SetRecord(RecordFn f) { rec_ = std::move(f); }
  void SetCalibration(CalibrationFn f) { calib_ = std::move(f); }
  void SetTimeText(TimeTextFn f) { time_text_ = std::move(f); }
  void SetEnabled(bool on) { enabled_ = on; }

  // A lighthouse controller or tracker: its serial and the key of its IMU source ("" none).
  void SetDevice(int id, const std::string &serial, const std::string &source);
  // Its pose in lighthouse space (head frame of its config), s on the pose clock.
  void OnPose(int id, double t, V3 p, const Quat &q);
  // An IMU sample of a source.
  void OnImu(const std::string &source, const ImuSample &s) override;

  // Worker round (every 0.25 s): samples, device clocks, windows, fit, offsets file.
  void Process(double now);
  // Once a second: true when the applied tilt changed; on and tilt then hold it. now: s, service clock.
  bool Step(double now, const GravityRef &ref, bool &on, M3 &tilt);

  // One window into the filter (Process calls it; replays call it with recorded windows), and its W line.
  void AddWindow(const GravityWindow &w);
  // The reference frame changes to key: the fit starts over (Process calls it; replays call it at K lines).
  void SetFrameKey(const std::string &key, double now);
  // The fit and its I line when windows came in and kFitEvery s have passed since the last fit.
  void FitIfDue(double now);
  // Writes gravity.json when kept offsets changed.
  void Flush(double now);

  // Sources of the devices with a calibration and a source of their own.
  std::set<std::string> WantedSources() const;
  GravityFit LastFit() const;
  std::map<std::string, GravityOffset> KeptOffsets() const { return saved_; }

 private:
  struct ImuS { double arr; int64_t tick; float a[3], g[3]; };
  struct PoseS { double t; V3 p; Quat q; };
  struct Bin { double dev, off; int n; };  // a kBin s bin of the device clock: arrival - device time, its least
  struct Rx {                              // a source
    std::deque<ImuS> s;                    // the last kKeepS s
    int64_t last = -1;                     // the newest sample's tick, unwrapped
    std::deque<Bin> bins;
    double a = 0, b = 0, ref = 0;          // device time s -> service clock: s + a + b (s - ref)
    bool mapped = false;
    double rate = 0;                       // samples/s
    int epoch = 0;                         // count of clock restarts
  };
  struct Dev {
    std::string serial, id, receiver;  // id: device id of serial; receiver: source key
    std::deque<PoseS> poses;           // the last kKeepS s
    int cfg = 0;                       // 0 not looked up, 1 calibration, -1 none
    M3 head_imu;
    V3 r_head;
    V3 bias, scale{1, 1, 1};
    double cpg = 0;                    // accelerometer counts per g, 0 unknown
    double lag = 0, next_lag = 0;
    bool has_lag = false, said = false, shared = false;
    double next = -1;                  // next window start, pose clock
    double redo = -1;                  // still windows before this were taken before the clock was known
    int epoch = -1;                    // source clock epoch of lag and next
  };
  struct Fit {
    bool ok = false;
    V3 G;
    double tx = 0, tz = 0, sd = 1e9, moving = 0;
    int devs = 0;
    std::map<std::string, GravityOffset> off;
    std::string key;
  };

  std::string dir_;
  EventSink *events_;
  RecordFn rec_;
  CalibrationFn calib_;
  TimeTextFn time_text_;
  std::atomic<bool> enabled_{true};
  bool invalid_file_ = false;
  // inputs, handed to Process under m_
  mutable std::mutex m_;
  std::map<int, std::pair<std::string, std::string>> dev_in_;  // id -> serial, source
  std::map<int, std::vector<PoseS>> pose_in_;
  std::map<int, double> pose_last_;
  std::map<std::string, std::vector<ImuS>> imu_in_;
  GravityRef ref_;
  Fit fit_;  // the newest fit, for Step
  int fit_seq_ = 0;
  GravityFit last_fit_;
  // Process's
  std::map<int, Dev> dev_;
  std::map<std::string, Rx> rx_;
  std::set<std::string> wanted_;
  // the filter state: gravity, then per device offset and tilt error (slot_: index); kP_ its covariance; kt_ the newest
  // window's start
  std::vector<double> kx_, kP_;
  std::map<std::string, int> slot_;
  std::map<std::string, double> born_;  // a device's first window in this reference frame
  // Per device: its newest window start (s), and the time before which its windows are left out (s).
  struct Seen {
    double last = -1e300, skip = -1e300;
  };
  std::map<std::string, Seen> seen_;
  double kt_ = -1, noise0_ = 1, noise1_ = 1, t_first_ = 1e300, t_last_ = -1e300;
  int nwin_ = 0;
  std::set<long long> mv_;  // window indices with a moving device
  std::map<std::string, GravityOffset> prior_, saved_;  // offsets read from gravity.json; offsets to keep
  std::string key_;
  double next_fit_ = 0, last_save_ = 0, last_log_ = -1e9;
  bool new_wins_ = false, dirty_ = false, applying_ = false;
  int said_state_ = -1;
  double said_tx_ = 0, said_tz_ = 0;
  // hold rule
  bool held_ = false;
  double settle_since_ = -1, held_tx_ = 0, held_tz_ = 0;
  // Step's
  int seen_seq_ = 0;
  bool on_ = false, good_ = false;
  double tx_ = 0, tz_ = 0;
  std::string fit_key_;
  Quat applied_;

  void Emit(double t, const char *code, std::vector<Field> fields);
  bool LoadCalibration(Dev &d, double now);
  void Ingest(Rx &r, const ImuS &s);
  void MapClock(Rx &r);
  double ImuTime(const Rx &r, const ImuS &s) const { double d = s.tick / 48e6; return d + r.a + r.b * (d - r.ref); }
  bool PoseAt(const Dev &d, double t, Quat &q, V3 &p) const;
  bool VelAt(const Dev &d, double t, V3 &v) const;
  void FindLag(Dev &d, const Rx &r, double now);
  void Windows(Dev &d, const Rx &r, const GravityRef &ref);
  const char *TakeWindow(const GravityWindow &w);
  int Slot(const std::string &dev, double t);
  void Report(double now);
  void Load();
  void Save(double now);
};

}  // namespace lhsync
