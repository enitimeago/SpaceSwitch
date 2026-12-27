// Status of the engine: what the service puts into the status message and what the tools print.
#pragma once
#include <string>
#include <vector>

#include "core/math/vec.h"
#include "core/room/station_snapshot.h"

namespace lhsync {

// The engine's part of the page state.
enum class EngineState { Paused, NoCameras, NoStations, Settling, Acquiring, Aligned };
// "paused", "no_cameras", "no_stations", "settling", "acquiring", "aligned".
const char *EngineStateName(EngineState s);

// Moving; Still: the head pose has not moved for 2 s; Frozen: the head pose has not changed for 10 s while the camera
// images changed.
enum class HeadMotion { Moving, Still, Frozen };
// "moving", "still", "frozen".
const char *HeadMotionName(HeadMotion m);

// What levels the room: None; Cameras (3 or more stations seen); Imu (SetGravity(true, ...)).
enum class LevelSource { None, Cameras, Imu };
// "none", "cameras", "imu".
const char *LevelSourceName(LevelSource s);

struct StationStatus {
  std::string serial;  // the station's key as SetStations gave it
  Generation generation = Generation::Unknown;
  int channel = 0;         // 1..16; 0 unknown
  int support = 0;         // sightings of the station in the alignment
  double seen_s = -1;      // s since the last sighting; < 0: not seen in this session
  double distance_m = 0;   // m from the headset; 0 without an alignment
};

struct EngineStatus {
  EngineState state = EngineState::NoCameras;

  // Cameras and link.
  int cameras_used = 0;        // calibrated cameras whose spots count
  double camera_fps = 0;       // camera frames per second, all cameras, last 2 s
  double spots_per_s = 0;      // spots per second, last 2 s
  double sightings_per_s = 0;  // spots attributed to a station per second, last 2 s
  double frame_age_s = -1;     // s since the last camera frame; < 0: none in this session
  double rtt_ms = 0;           // ms, clock round trip; 0 before the first
  HeadMotion head = HeadMotion::Moving;
  double head_s = 0;           // s the head state has held

  // Lighthouse.
  StationOrigin origin = StationOrigin::Runtime;
  bool settled = true;
  int stations_listed = 0;   // stations in the snapshot
  int stations_placing = 0;  // StationSnapshot::placing
  int tracked_devices = 0;  // lighthouse controllers and trackers with a pose in the last 2 s
  int worn_near_head = 0;   // of them, within 1 m of the head
  std::vector<StationStatus> stations;

  // Alignment.
  bool has = false;        // an alignment exists; lighthouse devices are placed with it
  bool locked = false;     // two stations have 10 fitting sightings each, or had and one still has
  bool paused = false;
  double yaw_deg = 0;      // reference frame to headset space
  V3 t;                    // m
  double median_deg = -1;  // median angular error of the sightings in use; < 0 without an alignment
  int sightings = 0;       // sightings in use
  double since_s = -1;     // s since the alignment was locked, or since the search started when none is
  double settling_cm = 0;  // cm the applied transform is behind the alignment (slew)

  // Timing.
  double pose_delay_ms = 0;
  bool delay_learned = false;

  // Level.
  LevelSource level_source = LevelSource::None;
  double tilt_deg = 0;      // tilt applied to the lighthouse frame
  double level_sd_deg = 0;  // spread of the camera level; the service puts the gravity filter's spread here for Imu
};

}  // namespace lhsync
