// Page model: what the pages show.
#pragma once
#include <cmath>
#include <deque>
#include <limits>
#include <string>
#include <vector>

#include "core/util/json.h"
#include "core/util/modules.h"

namespace lhsync {
namespace pages {

constexpr double kNone = std::numeric_limits<double>::quiet_NaN();
inline bool Has(double v) { return !std::isnan(v); }

struct StationInfo {
  std::string serial;
  int generation = 0;  // 1 or 2; 0 unknown
  int channel = 0;
  double support = kNone;     // sightings
  double seen_s = kNone;      // s since last seen; NaN: not seen
  double distance_m = kNone;
};

struct Candidate {
  std::string model, id, address;
};

struct EventLine {
  double t = 0;  // s, service clock
  std::string code, text;
};

struct StatusModel {
  bool received = false;      // a status message arrived
  std::string state;          // status state value
  std::vector<std::string> warnings;

  std::string hmd_model, streamer;

  std::string headset_model, headset_id, headset_address, firmware, part_version;
  std::string headset_choice;  // id of the headset chosen for the streamer (headset.choice); empty: automatic
  std::string part_ships;  // version the headset's module installs (headset.ships); empty without a module
  bool part_updatable = false;  // the connected part updates itself on update_headset (headset.updatable)
  std::string part_update;      // the part's last update line (headset.update); empty: none
  std::vector<Candidate> candidates;

  std::string link_state;
  double rtt_ms = kNone, camera_fps = kNone, spots_per_s = kNone, sightings_per_s = kNone, frame_age_s = kNone;
  int cameras_used = -1;
  std::string head;  // moving, still, frozen
  double head_s = kNone;  // s the head state has held (link.head_s)
  std::string error_code, error_text;

  std::string lighthouse_driver;
  bool settled = false;
  int stations_listed = -1, tracked_devices = -1, worn_near_head = -1;

  std::vector<StationInfo> stations;

  bool has_alignment = false, locked = false, paused = false;
  double yaw_deg = kNone, median_deg = kNone, sightings = kNone, since_s = kNone, settling_cm = kNone;
  std::vector<double> t_m;  // offset, m

  double pose_delay_ms = kNone;
  bool delay_learned = false;

  std::string level_source;
  double tilt_deg = kNone, level_sd_deg = kNone;

  bool has_tap = false, tap_installed = false;
  double tap_calls = kNone, tap_hmd_poses = kNone, tap_lighthouse_poses = kNone, tap_moved = kNone,
         tap_ns_per_call = kNone;

  bool has_origin = false;
  double origin_poses_per_s = kNone, origin_offset_writes = kNone;

  bool recording = false;
  std::string recording_path;

  // Controller relay (relay.*).
  std::string relay_part;      // none, no_key, offered, refused, ready; empty: no headset part sent its hello
  bool relay_capture = false;  // the host reads the controllers' inputs
  std::string relay_error;     // reason the host reads none; empty: none
  int relay_hands = 0;         // hands the headset part holds

  JVal settings;  // the status message's settings object
};

enum class StepState { NotYet, Running, Done, Failed };

struct AdbDevice {
  std::string serial;  // adb serial; shown nowhere
  std::string model;   // model name from the modules; empty: no module holds the codename
  std::string codename;
  bool authorized = false;
};

// Facts of the headset setup. The setup runner fills it; the Modules tab reads it.
struct SetupModel {
  std::vector<Module> modules;       // the built-in modules, then those of the modules folder
  std::vector<ModuleFault> faults;   // sub-folders of the modules folder that are no module
  bool adb_found = true;
  std::vector<AdbDevice> devices;
  std::string chosen_serial;    // device the steps use; empty: the first
  StepState root = StepState::NotYet;  // NotYet before the check, Done granted, Failed refused
  std::string part_installed;   // installed version; empty: not installed
  StepState install = StepState::NotYet;  // Running during the install, Failed after a failure
  std::string install_output;   // last output line of a failed command
  enum class Network { Unknown, Checking, Answers, Silent, Stopped } network = Network::Unknown;
  std::string network_address;
  // A running adb server of another version than the bundled client's.
  int adb_server_version = 0;   // version of the running server
  int adb_client_version = 0;   // version of the bundled client
  bool adb_question = false;    // the page asks before the server restart
  bool adb_declined = false;    // the restart was refused; no adb command runs until the tab is shown again
  // ssh_script install: the module id of the last start and its check.
  std::string ssh_id;
  StepState ssh_state = StepState::NotYet;
  std::string ssh_text;
  // Linux rows.
  bool pc_driver_installed = false;
  bool monado_enabled = false;
  bool monado_pending = false;  // on, from the next login
  std::string pc_update;        // version this app brings when what is installed is older; empty: none
  std::string pc_error;         // reason of the last failed command of these rows; empty: none
};

struct PageModel {
  std::string app_version;      // version of this app
  std::string host = "steamvr"; // from hello; "steamvr" or "monado"
  std::string service_version;
  std::string data_dir;
  bool linux_rows = false;      // the Modules tab shows the two rows for this computer
  bool not_responding = false;  // no message from the service for 3 s
  std::string no_service;       // while no service answers: "host_off", "driver_off" or empty (app/host_facts.h)
  std::string update_version;   // newer release found by the update check; empty: none
  bool remembered_headset = false;  // headsets.json holds a headset (no_part needs none)
  StatusModel status;
  std::deque<EventLine> events;  // newest last; at most kMaxEvents
  // The last "Save report" since the app started.
  enum class Report { None, Saved, Failed };
  Report report = Report::None;
  std::string report_file;  // Saved: the zip file's name
  SetupModel setup;

  static constexpr size_t kMaxEvents = 12;

  // Applies one protocol message (one JSON object). false when the text is no JSON object.
  bool ApplyMessage(const std::string &json_line);
  void ApplyMessage(const JVal &msg);
  // true while the service answers.
  bool Live() const { return status.received && !not_responding; }
  // Value of a boolean setting; def when the status carries none.
  bool Setting(const char *key, bool def) const;
};

// Status message fields into a StatusModel. Unknown fields are ignored; absent fields keep their defaults.
StatusModel ParseStatus(const JVal &msg);

// Loads a fixture: one JSON object, or newline-delimited messages. false when nothing parses.
bool LoadFixture(const std::string &text, PageModel &model);

}  // namespace pages
}  // namespace lhsync
