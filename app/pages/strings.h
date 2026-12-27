// Every user-visible string of the app, keyed by code. Placeholders are written {name}.
#pragma once
#include <cstring>
#include <string>
#include <utility>
#include <vector>

namespace lhsync {
namespace pages {

struct StringEntry {
  const char *code;
  const char *text;
};

// clang-format off
inline constexpr StringEntry kStrings[] = {
  {"app.title", "LHSync"},
  {"tab.status", "Status"},
  {"tab.details", "Details"},
  {"tab.settings", "Settings"},
  {"tab.modules", "Modules"},

  // State block: state.<state>.title and state.<state>.line.
  {"state.no_hmd.title", "No headset"},
  {"state.no_hmd.line", ""},
  {"state.lighthouse_hmd.title", "Off"},
  {"state.lighthouse_hmd.line", "The headset is lighthouse-tracked."},
  {"state.disabled.title", "Off"},
  {"state.disabled.line", "LHSync is off in Settings."},
  {"state.searching.title", "Looking for the headset"},
  {"state.searching.line", "Wake the headset. PC and headset must be on one network."},
  {"state.connecting.title", "Connecting"},
  {"state.connecting.line", "Headset part found at {address}."},
  {"state.part_error.title", "Headset part error"},
  {"state.part_error.line", "{text}"},
  {"state.no_cameras.title", "No camera frames"},
  {"state.no_cameras.line", "Put the headset on."},
  {"state.no_stations.title", "No base stations"},
  {"state.no_stations.line", "Switch on the base stations and a controller or tracker. {source} lists {n}; 2 are needed."},
  {"state.settling.title", "Base stations settling"},
  {"state.settling.line", "{source} is placing the base stations. Move a controller around the room."},
  {"state.acquiring.title", "Finding the base stations"},
  {"state.acquiring.line", "Look at each base station. {n} spots/s from the cameras."},
  {"state.acquiring_still.title", "Finding the base stations"},
  {"state.acquiring_still.line", "Move around. The headset has not moved for 2 s."},
  {"state.acquiring_frozen.title", "Finding the base stations"},
  {"state.acquiring_frozen.line", "Show {host}'s view in the headset. {host}'s headset pose has not changed for {n} s."},
  {"state.aligned.title", "Aligned"},
  {"state.aligned.line", "Median error {x}°"},
  {"state.paused.title", "Paused"},
  {"state.paused.line", "Lighthouse devices keep the last alignment."},
  {"state.not_responding.title", "Not responding"},
  {"state.not_responding.line", "Restart {host}."},
  {"state.host_off.title", "SteamVR is not running"},
  {"state.host_off.line", ""},
  {"state.host_off_monado.title", "No VR runtime is running"},
  {"state.host_off_monado.line", "Start WiVRn or Monado with its SteamVR Lighthouse driver on, or start SteamVR."},
  {"state.driver_off.title", "Switched off in SteamVR"},
  {"state.driver_off.line", "Switch LHSync on under Manage Add-ons in SteamVR's settings, then restart SteamVR."},

  {"host.steamvr", "SteamVR"},
  {"host.monado", "Monado"},

  // Message bars: warning.<code>.text and warning.<code>.button.
  {"warning.restart_steamvr.text", "SteamVR's setting \"activateMultipleDrivers\" was off. LHSync turned it on. Restart SteamVR."},
  {"warning.restart_steamvr.button", ""},
  {"warning.space_calibrator_loaded.text", "Space Calibrator's driver is loaded. It also moves lighthouse devices."},
  {"warning.space_calibrator_loaded.button", ""},
  {"warning.origin_offset_changed.text", "Another program changed the offset of the lighthouse tracking origin. LHSync set it again."},
  {"warning.origin_offset_changed.button", ""},
  {"warning.no_part.text", "No headset part answers on this network."},
  {"warning.no_part.button", "Set up a headset"},
  {"warning.part_old.text", "Headset part {a}. Its module installs {b}."},
  {"warning.part_old.button", "Update"},
  {"warning.level_none.text", "No level source: 2 base stations and no tracker accelerometer."},
  {"warning.level_none.button", ""},
  {"warning.relay_restart.text", "A controller was on before LHSync read the controllers. Restart SteamVR, or switch the controller off and on."},
  {"warning.relay_restart.button", ""},
  {"warning.update_available.text", "LHSync {v} is available."},
  {"warning.update_available.button", "Open download page"},

  // Status tab.
  {"button.realign", "Realign"},
  {"button.pause", "Pause"},
  {"button.resume", "Resume"},
  {"row.headset", "Headset"},
  {"row.cameras", "Cameras"},
  {"row.stations", "Base stations"},
  {"row.alignment", "Alignment"},
  {"row.report", "Report"},
  {"row.report.description", "The last 10 minutes, the log and the settings, as a zip file"},
  {"row.report.saved", "Saved {file}. It is in reports in the data folder."},
  {"row.report.failed", "The report file cannot be written"},
  {"button.save_report", "Save report"},
  {"value.headset", "{model}, {address}"},
  {"value.camera_fps", "{n} frames/s"},
  {"value.stations_seen", "{a} of {b} seen"},
  {"value.stations_listed", "{b} listed"},
  {"value.aligned_for", "Aligned for {t}"},
  {"value.searching_for", "Searching for {t}"},
  {"station.generation", "{g}, channel {c}"},
  {"station.seen_now", "Seen now"},
  {"station.seen_ago", "Seen {t} ago"},
  {"station.not_seen", "Not seen yet"},
  {"station.sightings", "{n} sightings"},
  {"station.distance", "{d} m"},
  {"duration.s", "{n} s"},
  {"duration.min", "{n} min"},
  {"duration.h", "{h} h {m} min"},
  {"value.none", "—"},

  // Details tab.
  {"details.headset", "Headset"},
  {"details.model", "Model"},
  {"details.id", "Id"},
  {"details.address", "Address"},
  {"details.firmware", "Firmware"},
  {"details.part", "Headset part"},
  {"details.streamer", "Streamer"},
  {"details.cameras_used", "Tracking cameras in use"},
  {"details.lighthouse", "Lighthouse"},
  {"details.station_source", "Station source"},
  {"details.devices_moved", "Devices moved"},
  {"details.alignment", "Alignment"},
  {"details.yaw", "Yaw"},
  {"details.offset", "Offset"},
  {"details.median_error", "Median error"},
  {"details.sightings", "Sightings in use"},
  {"details.settling", "Settling"},
  {"details.timing", "Timing"},
  {"details.pose_delay", "Pose delay"},
  {"details.round_trip", "Round trip"},
  {"details.spots", "Spots per second"},
  {"details.sightings_per_s", "Sightings per second"},
  {"details.level", "Level"},
  {"details.level_source", "Source"},
  {"details.tilt", "Tilt"},
  {"details.spread", "Spread"},
  {"details.host", "Host"},
  {"details.tap", "Tap"},
  {"details.pose_updates", "Pose updates"},
  {"details.poses_moved", "Poses moved"},
  {"details.ns_per_call", "Nanoseconds per call"},
  {"details.poses_per_s", "Poses per second"},
  {"details.offset_writes", "Offset writes"},
  {"details.events", "Events"},
  {"details.files", "Files"},
  {"button.open_data_folder", "Open data folder"},
  {"button.open_log", "Open log"},
  {"source.steamvr", "SteamVR"},
  {"source.monado", "Monado"},
  {"source.openhouse", "OpenHouse"},
  {"level.cameras", "cameras"},
  {"level.imu", "tracker accelerometers"},
  {"level.none", "none"},
  {"value.installed", "Installed"},
  {"value.not_installed", "Not installed"},
  {"value.learned", "{ms} ms, learned"},
  {"value.not_learned", "{ms} ms, not learned"},
  {"value.ms", "{n} ms"},
  {"value.deg", "{n}°"},
  {"value.cm", "{n} cm"},
  {"value.offset", "{x}, {y}, {z} m"},
  {"value.per_s", "{n}/s"},
  {"value.events_count", "{n} events"},

  // Settings tab.
  {"setting.enabled", "LHSync"},
  {"setting.level_with_imu", "Level with tracker accelerometers"},
  {"setting.hide_unplaced", "Hide devices until aligned"},
  {"setting.record_sessions", "Record every session"},
  {"setting.show_window_on_start", "Open this window when SteamVR starts"},
  {"setting.check_updates", "Check for new versions"},
  {"setting.controller_relay", "Use lighthouse controllers in the headset's dashboard"},
  {"setting.controller_relay.none", "The connected headset part takes no controllers."},
  {"setting.controller_relay.no_key", "The headset part has no relay key. Use Install over SSH on the Modules tab."},
  {"setting.controller_relay.refused", "The headset part holds another PC's relay key. Use Install over SSH on the Modules tab."},
  {"setting.controller_relay.error", "{text}"},
  {"setting.headset", "Headset"},
  {"setting.headset.auto", "Automatic"},
  {"setting.headset.candidate", "{model}, {id}"},
  {"setting.headset.address", "Address"},
  {"setting.headset.address.placeholder", "192.168.1.50"},
  {"setting.room", "Room"},
  {"button.reset_room", "Reset room"},
  {"dialog.reset_room.title", "Reset room"},
  {"dialog.reset_room.text", "Reset room forgets the reference frame, the level and the station places."},
  {"button.cancel", "Cancel"},
  {"toggle.on", "On"},
  {"toggle.off", "Off"},

  // Modules tab.
  {"modules.pc_driver", "SteamVR driver"},
  {"modules.pc_monado", "Run with WiVRn and Monado"},
  {"modules.pc_monado.pending", "Log out and in to finish."},
  {"modules.pc_monado.update", "Switch off and on to update to {v}."},
  {"modules.pc_update", "{v} is ready to install."},
  {"modules.device", "Headset"},
  {"modules.device.usb", "{model} over USB"},
  {"modules.device.network", "{model} over the network"},
  {"modules.device.found", "Headset over USB"},
  {"modules.device.found_network", "Headset over the network"},
  {"modules.connect", "Connect the headset over USB or network adb"},
  {"modules.usb_debugging", "Allow USB debugging in the headset"},
  {"modules.root", "Allow root access for Shell in Magisk"},
  {"modules.not_installed", "{model}, not installed"},
  {"modules.installed", "{model}, {v} installed"},
  {"modules.installing", "Installing"},
  {"modules.starting", "Starting"},
  {"modules.silent", "{v} installed. It does not answer on the network."},
  {"modules.stopped", "{v} installed. It is not running."},
  {"modules.no_module", "No module for this headset"},
  {"modules.adb_missing", "adb was not found. Install android-tools, then restart LHSync."},
  {"modules.adb_other_server", "adb server {a} runs; this app uses adb {b}. Open this tab again to restart it."},
  {"modules.ssh.placeholder", "user@address"},
  {"modules.ssh.invalid", "Type the address as user@address."},
  {"modules.ssh.checking", "Looking for the headset part"},
  {"modules.ssh.no_answer", "No answer on the network"},
  {"modules.ssh.answers", "Answers at {address}"},
  {"modules.ssh.ran_already", "{v} ran already. See the terminal."},
  {"modules.part.title", "{model} on the network"},
  {"modules.part.running", "{v} running"},
  {"modules.no_file", "{file} is not in the module's folder"},
  {"modules.install_failed", "The install command ended with exit code {n}"},
  {"modules.folder", "Modules folder"},
  {"button.open_modules_folder", "Open"},
  {"dialog.adb_restart.title", "Restart adb"},
  {"dialog.adb_restart.text", "An adb server of version {a} runs. This app's adb is version {b}. A restart ends the connections of the running server."},
  {"button.restart", "Restart"},
  {"button.install", "Install"},
  {"button.update", "Update"},
  {"button.reinstall", "Reinstall"},
  {"button.uninstall", "Uninstall"},
  {"button.install_ssh", "Install over SSH"},
  {"button.save", "Save"},
};
// clang-format on

// Text of a code; the code itself when the table has no entry for it.
inline const char *Str(const char *code) {
  for (const StringEntry &e : kStrings)
    if (std::strcmp(e.code, code) == 0) return e.text;
  return code;
}

inline bool HasStr(const std::string &code) {
  for (const StringEntry &e : kStrings)
    if (code == e.code) return true;
  return false;
}

// Text of a code with each {name} replaced by its value.
inline std::string StrFill(const char *code, const std::vector<std::pair<const char *, std::string>> &values) {
  std::string s = Str(code);
  for (const auto &kv : values) {
    std::string key = std::string("{") + kv.first + "}";
    for (size_t p = s.find(key); p != std::string::npos; p = s.find(key, p + kv.second.size()))
      s.replace(p, key.size(), kv.second);
  }
  return s;
}

}  // namespace pages
}  // namespace lhsync
