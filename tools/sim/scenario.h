// Scenario of the simulator: a room, a headset, a head path and the noise of every input.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "core/math/vec.h"
#include "core/util/json.h"

namespace lhsync {
namespace sim {

// Raw lighthouse space to headset space: p_headset = scale * Ry(yaw) * Tilt * p_raw + t.
struct AlignmentSpec {
  double yaw_deg = 0;
  V3 t_m;
  double scale = 1;
  double tilt_deg = 0;       // tilt of raw lighthouse space against gravity
  double tilt_axis_deg = 0;  // horizontal axis of the tilt: 0 is +x, 90 is +z
};

struct StationSpec {
  std::string serial;
  V3 p_m;       // world
  V3 aim_m;     // world point the station faces
  int generation = 2;  // 1 or 2
  int channel = 0;     // 1..16 for generation 2; 0 none
};

// A rigid error of the reported poses of the listed stations, world frame: a turn by the rotation vector rot_deg about
// pivot_m, then a shift by p_m.
struct ReportErrorSpec {
  std::vector<std::string> stations;
  V3 p_m;
  V3 rot_deg;  // rotation vector, deg
  V3 pivot_m;
  bool devices = false;  // the lighthouse devices nearest these stations are tracked in the same wrong place
};

struct LampSpec {
  V3 p_m;
  double area_m2 = 0.03;
};

struct WornSpec {
  int device = 1;
  V3 offset_m;           // head-yaw frame: x right, y up, -z forward
  double rate_hz = 10;
  double noise_m = 0.001;
  double from_s = 0;     // reported in [from_s, to_s)
  double to_s = 1e18;
};

struct SegmentSpec {
  enum Kind { Wander, Still, Turn, Walk } kind = Wander;
  double duration_s = 0;  // Turn: |turn_deg| / rate_dps plus 0.5 s; Walk: distance / speed_mps
  double turn_deg = 0;
  double rate_dps = 120;
  double to_center_m[2] = {0, 0};  // Walk: the free motion's new centre (world x, z)
  double speed_mps = 1.0;          // Walk
};

struct HostEventSpec {
  enum Kind { Freeze, Break, Recenter, Drift } kind = Freeze;
  double t_s = 0;
  double duration_s = 0;  // Freeze, Break and Drift
  double yaw_deg = 0;     // Recenter, Drift (moved evenly over duration_s), and Break with a move at its end
  V3 t_m;
};

struct SourceEventSpec {
  double t_s = 0;
  int settled = -1;       // -1 unchanged, 0 false, 1 true
  int64_t epoch = -1;     // -1 unchanged
  bool has_room = false;
  std::string room;
  bool redraw = false;    // new placement errors (the lighthouse driver placed the stations again)
};

// The lighthouse driver places raw space anew at t_s: p_raw = Ry(yaw) * Tilt * p_raw_before + t. Stations and devices are
// reported in the new space.
struct RawMoveSpec {
  double t_s = 0;
  double yaw_deg = 0;
  double tilt_deg = 0, tilt_axis_deg = 0;  // as in AlignmentSpec
  V3 t_m;
};

// Someone moves a station at t_s, world frame. The lighthouse driver reports it at its new place.
struct StationMoveSpec {
  double t_s = 0;
  std::string station;
  V3 by_m;
};

// The head path's free motion.
struct HeadSpec {
  double center_m[2] = {0, 0};  // world x, z
  double radius_m = 0.8;        // Lissajous amplitude
  double height_m = 1.7;
  double spin_dps = 10;         // steady turn about the vertical
  double look_deg = 30;         // amplitude of the look-around
  double look_period_s = 6;
  double pitch_deg = 10;        // mean pitch, up positive
  double pitch_swing_deg = 8;
};

// Every noise and error source, each with its unit.
struct NoiseSpec {
  double pixel_sd_px = 0.15;          // px, spot centre noise per axis
  double dot_sr_m = 4e-4;             // sr * m, a station dot's solid angle times its distance
  int dot_peak = 255;                 // brightest pixel of a station dot
  double pose_sd_m = 0.0003;          // m, head position noise per axis and pose
  double pose_sd_deg = 0.02;          // deg, head orientation noise per pose
  double pose_delay_s = 0.01515;      // s, a head pose stamped t is the head at t + pose_delay_s
  double pose_delay_sd_s = 0.0005;    // s, per pose
  double host_rate_hz = 90;           // head poses per second
  double clock_offset_s = 1000;       // s, headset clock minus PC clock at the start
  double clock_drift_ppm = 20;        // headset clock rate minus 1, ppm
  double rtt_min_s = 0.003;           // s, shortest clock round trip
  double rtt_jitter_s = 0.002;        // s, mean of the exponential part of each round trip leg
  double ping_rate_hz = 1;            // clock round trips per second
  double rtt_stall_share = 0;         // share of clock round trips with a stall on one leg
  double rtt_stall_s = 0.05;          // s, mean stall; a stall is uniform in [0.5, 1.5] times it
  double link_delay_s = 0.003;        // s, camera frame from detection to arrival
  double link_jitter_s = 0.002;       // s, mean of the exponential part of it
  double poll_lag_max_s = 0.010;      // s, detection time minus exposure time, uniform in [0, max]; detection rigs
  double frame_time_sd_s = 0.0001;    // s, exposure time noise; exposure rigs
  double placement_sd_m = 0.01;       // m, reported station position error per axis; all stations but the one
                                      // nearest the raw origin
  double placement_sd_deg = 0.35;     // deg, reported station orientation error per axis; as placement_sd_m
  double replace_every_s = 0;         // s, new placement errors this often; 0 never
  double station_fov_deg = 150;       // deg, full cone a station lights
  double station_range_m = 8;         // m
  double rotor_visible = 0.5;         // share of a rotor turn a short frame sees the station in
  double sync_flash_area_m2 = 0.05;   // m^2, generation 1 sync flash blob, as a light source area
  double sync_flash_share = 0.25;     // share of short frames that hold a generation 1 sync flash
  int dim_blobs = 0;                  // dim blobs per short frame (other lights)
  int short_mean10 = 320;             // mean brightness * 10 of a short frame
  int long_mean10 = 1050;             // mean brightness * 10 of a long frame
};

// Short-frame cadence.
struct CadenceSpec {
  double short_period_s = 0;  // 0: from the rig
  int long_frames = -1;       // -1: from the rig
};

// Station source facts over time (StationSnapshot).
struct SourceSpec {
  std::string origin = "runtime";  // runtime, openhouse, other
  bool held = false;
  bool settled = true;
  std::string room;
  std::vector<SourceEventSpec> events;
};

// IMU of a worn device: accelerometer and gyroscope samples in counts, generated from the device's true motion and
// gravity, fed to a GravityFilter with the factory calibration below.
struct ImuSpec {
  int device = 1;                    // a device of worn[]
  double rate_hz = 1000;             // samples per second
  double acc_noise_mps2 = 0.02;      // m/s^2 per axis and sample
  double gyro_noise_dps = 0.1;       // deg/s per axis and sample
  V3 acc_offset_mps2{0.1, -0.1, 0.05};  // m/s^2, IMU axes: what the factory calibration leaves
  V3 gyro_bias_dps{0.3, -0.2, 0.1};  // deg/s
  double counts_per_g = 4096;        // accelerometer counts per 9.80665 m/s^2
  double gyro_counts_per_dps = 16.4; // gyroscope counts per deg/s
  double clock_drift_ppm = 30;       // device clock (48 MHz) rate minus 1, ppm
  double read_delay_s = 0.002;       // s, sample to arrival on the service clock
  double read_jitter_s = 0.001;      // s, mean of the exponential part of it
  V3 mount_rot_deg;                  // rotation vector, device axes against the head-yaw frame
  double sway_deg = 30;              // the device's own turning about its x and z axes, amplitude
  double sway_period_s = 2.5;
  // Factory calibration (core/gravity/imu.h ImuCalibration).
  V3 cal_bias_mps2;                  // accelerometer bias, m/s^2
  V3 cal_scale{1, 1, 1};             // accelerometer scale
  V3 head_imu_rot_deg;               // rotation vector of head <- IMU
  V3 r_head_m;                       // IMU place in the device's head frame, m
  bool calibrated = true;            // false: the filter gets no calibration for the device
};

// An engine command at t_s: "realign", "reset_room", "pause", "resume".
struct CommandSpec {
  double t_s = 0;
  std::string command;
};

struct Scenario {
  std::string name;
  std::string rig_path;  // absolute or relative to the scenario file
  double duration_s = 300;
  uint64_t seed = 1;
  AlignmentSpec alignment;
  std::vector<StationSpec> stations;
  std::vector<ReportErrorSpec> report_errors;
  std::vector<LampSpec> lamps;
  std::vector<WornSpec> worn;
  std::vector<SegmentSpec> path;
  std::vector<HostEventSpec> host_events;
  std::vector<RawMoveSpec> raw_moves;          // in time order
  std::vector<StationMoveSpec> station_moves;
  HeadSpec head;
  NoiseSpec noise;
  CadenceSpec cadence;
  SourceSpec source;
  std::vector<ImuSpec> imu;
  std::vector<CommandSpec> commands;  // in time order
};

// Reads a scenario. false: *error names the key or value at fault ("unknown key \"x\" in stations[1]").
bool ParseScenario(const std::string &text, Scenario &s, std::string *error);

}  // namespace sim
}  // namespace lhsync
