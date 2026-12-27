// Solver: sightings (rays in headset space) and station poses (reference frame) to the alignment x = (yaw, t),
// p_headset = Ry(yaw) p_reference + t.
#pragma once
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <functional>
#include <map>
#include <mutex>
#include <random>
#include <set>
#include <string>
#include <deque>
#include <vector>

#include "core/math/mat.h"
#include "core/math/quat.h"
#include "core/math/vec.h"
#include "core/room/station.h"
#include "core/solve/alignment.h"
#include "core/solve/constants.h"
#include "core/solve/rays.h"
#include "core/util/event.h"

namespace lhsync {

// Emits one event: its code ("<component>.<event>") and fields. The receiver sets the time.
using EmitFn = std::function<void(const char *code, std::vector<Field> fields)>;

using X4 = Alignment;

// A blob of solid angle sr seen from o is a dot of the station at p: sr times the squared distance is at most
// kMaxSource, or sr times the distance is at most twice lim (the dots' size learned, sr m; 0: none yet).
inline bool FromStation(double sr, V3 p, V3 o, double lim) {
  double d2 = dot(p - o, p - o);
  return sr * d2 <= kMaxSource || (lim > 0 && sr * std::sqrt(d2) <= 2 * lim);
}

// Result of one solver step.
struct StepStat {
  int n = 0;
  bool has_med = false, has_per = false, jump = false, has_acq = false, cond = false;
  double med = 0;
  std::map<std::string, int> per;
  std::map<std::string, double> per_med;  // bright sightings within GATE per station: median miss (deg)
  std::map<std::string, double> last;  // time of the newest inlier sighting per station (s)
  int acq_sa = 0, acq_cur = 0, acq_tight = 0;
};

class Solver {
  friend struct EngineProbe;

 public:
  // Tilt about the pivot, then x; sd: standard error of the tilt from LEVEL_SLICES time slices of the sightings (rad).
  struct LevelR { X4 x{}; M3 tilt; int stations = 0; double med = 0, sd = 0; };
  // A tilt about one horizontal axis (rad), the spread of its time slices (rad), the sightings' median miss (deg).
  struct AxisR { double theta = 0, sd = 0, med = 0; int slices = 0; };

  Solver(EmitFn emit, uint64_t seed, std::map<std::string, V3> fix);
  // Median horizontal distance (m) of the lighthouse devices worn or held from the head under alignment x; NaN with
  // fewer than 20 samples.
  using BodyFn = std::function<double(const X4 &)>;
  void SetBody(BodyFn f) { body_ = std::move(f); }
  // Correlation of their horizontal motion with the head's under alignment x (+1 along, -1 against, 0 lying still), and
  // the head's path meanwhile (m); NaN without motion.
  using MotionFn = std::function<double(const X4 &, double &)>;
  void SetMotion(MotionFn f) { motion_ = std::move(f); }
  void Reset(const X4 &x);
  void Clear();  // drops the sightings and the alignment; the stations stay
  void DropStations();  // drops the stations, their channels and their measured places
  // g: the frame time on the headset's clock (s; NaN while the frame grid is unknown).
  void Add(double t, V3 o, V3 d, double g, int cam, bool bright, double sr);
  void Replace(double from, const std::vector<double> &T, const std::vector<V3> &O, const std::vector<V3> &D,
               const std::vector<double> &G, const std::vector<int> &C, const std::vector<char> &B,
               const std::vector<float> &A);  // replaces the rays at or after from
  void SetStation(const std::string &serial, V3 p, const M3 &R);
  void SetChannel(const std::string &serial, int channel);
  void SetFramePeriod(double p) { frame_p_ = p; }  // s between short frames
  void AddFrame(double t, double g, int cam, V3 o, const M3 &R);  // every short frame; camera pose in headset space
  void SetInImage(std::function<bool(int cam, V3 d)> f) { in_image_ = std::move(f); }
  void PoseBreak(double t);
  // Forgets the kept height. For a change of the stations' heights.
  void DropHeights();
  // The headset space moved by J = (Ry(yaw), T) at t: the rays and camera frames before t, the alignments held and the
  // held heights move with it.
  void Carry(double t, double yaw, V3 T);
  // The stations moved at t (a new station source epoch with a station kEpochMoved from its place): sightings before t
  // are not used.
  void StationsMoved(double t);
  // Acquisitions whose stations lie within kRefuseNear m of where x puts them are refused until the newest sighting is
  // past until (s).
  void Refuse(const X4 &x, double until) {
    refused_x_ = x;
    refused_until_ = until;
    refused_wins_ = 0;
  }
  void DropRefusal() { refused_until_ = -1e18; }
  StepStat Step(double now);
  bool has_x() const { return has_x_; }
  size_t rays() const { std::lock_guard<std::mutex> g(m_); return rt_.size(); }
  void SetDimDots(bool on) { dim_dots_ = on; }  // true: dim sightings count as in a starved room
  bool starved() const { return starved_; }
  double dot_size() const { return dot_; }  // sr m (FromStation)
  int resets() const { return resets_; }
  X4 x() const { return x_; }
  // The drift meter: each new bright sighting's miss at its station (mm) against the applied alignment (SetShown), and
  // again kMeterAfter s later against the alignment fitted by then.
  struct Meter { std::vector<double> shown, after; };
  void SetShown(const X4 &x) { shown_ = x; has_shown_ = true; }
  std::map<std::string, Meter> TakeMeter() { std::map<std::string, Meter> m; m.swap(meter_); return m; }
  // Stations sorted by key, as the solver uses them: positions S and facing axes Z (reference frame).
  void Stations(std::vector<std::string> &keys, std::vector<V3> &S, std::vector<V3> &Z) const;
  bool measured(const std::string &serial) const { return fix_.count(serial) && !stale_.count(serial); }
  // A measured place for a station (two-station rooms), or none.
  void SetFix(const std::string &serial, V3 p) { fix_[serial] = p; }
  void DropFix(const std::string &serial) { fix_.erase(serial); stale_.erase(serial); }
  // Each station's place in headset space from the sightings since the last pose break: position, covariance (m^2),
  // inliers, 5 cm head cells they came from, time of the oldest one.
  struct Seen { V3 q; M3 C; int n = 0, cells = 0; double t0 = 0; };
  bool Triangulate(std::map<std::string, Seen> &out);
  // The camera level: a refit with the stations tilted about pivot (reference frame).
  bool Level(V3 pivot, LevelR &out);
  bool LevelAxis(V3 pivot, V3 axis, AxisR &out);  // two stations: the tilt about the axis across them
  void Relevel(const X4 &x);  // the alignment for the stations after a level step

  // Geometry, also used by PoseTiming.
  static void Predict(const X4 &x, const std::vector<V3> &S, const std::vector<V3> &Z, std::vector<V3> &P, std::vector<V3> &Zq);
  static void Nearest(const std::vector<V3> &P, const std::vector<V3> &Zq, V3 o, V3 d, int &k, double &a);

 private:
  struct FitR { bool ok = false; X4 x{}; int n = 0; bool cond = false; M3 tilt; double theta = 0; };

  mutable std::mutex m_;
  std::vector<double> rt_, rg_;
  std::vector<V3> ro_, rd_;
  std::vector<int> rc_;
  std::vector<char> rb_;
  std::vector<float> ra_;
  std::map<std::string, std::pair<V3, M3>> S_;
  std::map<std::string, int> ch_;
  std::map<std::string, V3> fix_;
  std::set<std::string> stale_;
  bool has_x_ = false, has_anchor_ = false, has_acq_x_ = false, has_shown_ = false;
  X4 x_{}, anchor_{}, acq_x_{}, shown_{};
  std::map<std::string, Meter> meter_;
  double since_ = -1e18, brk_ = -1e18, last_acq_ = -1e18, seen_ = -1e18, last_id_ = -1e18, last_layout_ = -1e18;
  std::atomic<double> frame_p_{0};
  struct CamFrame { double t, g; int cam; V3 o; M3 R; };
  std::deque<CamFrame> frames_;
  std::function<bool(int, V3)> in_image_;
  std::string id_said_;
  std::map<std::string, double> layout_said_;  // stations the layout check reported, and their distance off (m)
  EmitFn emit_;
  std::mt19937_64 rng_;
  StepStat stat_;
  bool has_stat_ = false;
  int resets_ = 0;
  BodyFn body_;
  MotionFn motion_;
  X4 refused_x_{};
  double refused_until_ = -1e18;
  int refused_sa_ = -1;     // the last acquisition's best refused candidate: thinned support; -1: none
  int refused_tight_ = -1;  // its sightings within TIGHT_DEG (Score)
  X4 refused_best_{};       // its alignment
  int refused_wins_ = 0;    // acquisitions without a fit in which a refused candidate had the support to take over
  bool acq_forced_ = false;  // the last acquisition replaced the current fit by the mirror check
  bool acq_wait_ = false;    // the last acquisition's mirror tie waits for more evidence: no candidate
  double tie_since_ = -1;    // time of the first acquisition of the waiting mirror tie; -1: none
  bool acq_dim_ = false;  // the last acquisition used dim rays (Bright): it needs twice the support
  std::atomic<bool> starved_{false};  // under 5% of 200 or more recent rays are bright
  std::atomic<double> dot_{0};
  double dot_said_ = 0;
  bool Starved(const Rays &r) const;
  bool OnLamp(const X4 &x, const Rays &r, std::string &which) const;
  // true: dim sightings always count (RigTraits::dim_dots).
  std::atomic<bool> dim_dots_{false};
  double DimGate() const { return starved_ ? INLIER : -1; }
  int amb_state_ = 0;  // the mirror check's last outcome; an event goes out when it changes
  double kept_said_ = -1e18;  // time of the last align.candidate_refused event
  std::map<int, double> held_h_;  // s the locked, pinned fit held each height (kHeightBin steps)
  double held_t_ = -1e18;  // time of the Step that last added to held_h_
  // The most held height of held, once held kHeightKeep s.
  static bool KeptHeight(const std::map<int, double> &held, double &h);
  // The alignment and held heights before the last carried jump, until the carried fit has inliers after it.
  bool has_unc_ = false;
  X4 unc_x_{};
  std::map<int, double> unc_h_;
  double unc_t_ = 0;

  Rays GetRays(double t0);
  void Support(const X4 &x, const std::vector<V3> &S, const std::vector<V3> &Z, const Rays &r, double gate, std::vector<int> &cnt) const;
  static int Score(const std::vector<int> &c);
  static void Cells(const Rays &r, const std::vector<char> &use, std::vector<int> &cnt);
  // pivot: also fits a tilt of the stations about it (6 DOF, FitR::tilt); with axis (horizontal unit vector), only
  // about that axis (5 DOF, FitR::theta).
  FitR Fit(const X4 &x0, const std::vector<V3> &S, const std::vector<V3> &Z, const Rays &r, double now, double gate,
           const X4 *xa, const V3 *pivot = nullptr, double dim_gate = 180, const V3 *axis = nullptr,
           const std::vector<int> *who = nullptr);
  void Hypotheses(const Rays &r, const std::vector<V3> &S, std::vector<X4> &H, int M = 4000);
  void BatchSupport(const std::vector<X4> &H, const std::vector<V3> &S, const std::vector<V3> &Z, const Rays &r,
                    const std::vector<int> &idx, double gate, std::vector<int> &out) const;
  static Rays Thin(const Rays &r);
  // The bright rays of r (kBright); all of r when under 5% of 200 or more rays are bright (starved).
  Rays Bright(const Rays &r) const;
  bool Acquire(double now, X4 &best, int &bs, int &tight);
  void Regain(double now, int cur, int sa);
  int ThinnedScore(const X4 &x, double now);
  // 1: the lighthouse devices worn or held favour a, 2: b, 0: neither.
  int BodyFavours(const X4 &a, const X4 &b, double &da, double &db, std::string &how, double *ma = nullptr,
                  double *mb = nullptr) const;
  bool MotionDenies(const X4 &x) const;
  void CheckMirror(X4 &best, int &bs, const std::vector<V3> &S, const std::vector<V3> &Z, const Rays &r, const Rays &t,
                   double now);
  void CheckIdentity(double now, const std::vector<std::string> &keys, const std::vector<V3> &S, const std::vector<V3> &Z);
  // The rotor check's inputs: the frame period, the stations (of keys) with a channel of their own and their rotor
  // periods, the bright rays and the short frames since the last pose break.
  struct RotorCtx {
    double P = 0;
    std::vector<size_t> u;
    std::vector<double> tu;
    Rays r;
    std::vector<CamFrame> fr;
  };
  bool RotorContext(const std::vector<std::string> &keys, RotorCtx &c);
  // Under alignment x: the stations' places, the ones (of u) seen enough to score, their scores for each rotor of u,
  // the station (of u) each one's sightings name, and the gain of that naming over the alignment's own in all.
  struct RotorId {
    std::vector<V3> Pq, Zq;
    std::vector<size_t> at;
    std::vector<std::vector<double>> sc;
    std::vector<int> is;
    double gain = 0;
  };
  bool RotorNaming(const RotorCtx &c, const X4 &x, size_t nkeys, const std::vector<V3> &S, const std::vector<V3> &Z,
                   RotorId &o) const;
  void CheckLayout(const std::vector<std::string> &keys, const std::vector<V3> &S, const std::vector<V3> &Z);
};

// Yaw and translation taking the points S onto Q, least squares.
Alignment YawFit(const std::vector<V3> &S, const std::vector<V3> &Q);

}  // namespace lhsync
