// Strings table, status parsing (unknown and missing fields), commands, modules.
#include <cmath>
#include <set>
#include <string>

#include "app/pages/command.h"
#include "core/rig/registry.h"
#include "core/util/modules.h"
#include "app/pages/strings.h"
#include "ui_test_util.h"

using namespace uitest;
using namespace lhsync::pages;

TEST_CASE("strings: an entry for every state value and warning code") {
  const char *states[] = {"no_hmd",     "lighthouse_hmd", "disabled",    "searching", "connecting", "part_error",
                          "no_cameras", "no_stations",    "settling",    "acquiring", "aligned",    "paused",
                          "acquiring_still", "acquiring_frozen", "not_responding"};
  for (const char *s : states) {
    CHECK_MESSAGE(HasStr(std::string("state.") + s + ".title"), s);
    CHECK_MESSAGE(HasStr(std::string("state.") + s + ".line"), s);
    CHECK(std::string(Str((std::string("state.") + s + ".title").c_str())).size() > 0);
  }
  const char *warnings[] = {"restart_steamvr", "space_calibrator_loaded", "origin_offset_changed", "no_part",
                            "part_old",        "level_none",              "relay_restart",         "update_available"};
  for (const char *w : warnings) {
    CHECK_MESSAGE(HasStr(std::string("warning.") + w + ".text"), w);
    CHECK_MESSAGE(HasStr(std::string("warning.") + w + ".button"), w);
  }
  CHECK(std::string(Str("warning.no_part.button")) == "Set up a headset");
  CHECK(std::string(Str("warning.part_old.button")) == "Update");
  CHECK(std::string(Str("warning.update_available.button")) == "Open download page");
  CHECK(std::string(Str("state.no_stations.line")) ==
        "Switch on the base stations and a controller or tracker. {source} lists {n}; 2 are needed.");

  std::set<std::string> codes;
  for (auto &e : kStrings) CHECK_MESSAGE(codes.insert(e.code).second, e.code);
  CHECK(std::string(Str("no.such.code")) == "no.such.code");
  CHECK(StrFill("value.headset", {{"model", "M"}, {"address", "A"}}) == "M, A");
}

TEST_CASE("state view: titles and lines with their values") {
  PageModel m = Fixture("status_aligned.json");
  StateView v = StateOf(m);
  CHECK(v.title == "Aligned");
  CHECK(v.line == "Median error 0.14°");
  CHECK(v.icon == lhsync::ui::StateIcon::Success);
  // The page still shows two stations; the source lists one now.
  m.status.state = "no_stations";
  m.status.lighthouse_driver = "openhouse";
  m.status.stations_listed = 1;
  REQUIRE(m.status.stations.size() == 2);
  CHECK(StateOf(m).line ==
        "Switch on the base stations and a controller or tracker. OpenHouse lists 1; 2 are needed.");
  CHECK(StateOf(m).icon == lhsync::ui::StateIcon::Caution);
  m.status.state = "acquiring";
  m.status.head = "frozen";
  m.status.head_s = 12;
  CHECK(StateOf(m).line == "Show SteamVR's view in the headset. SteamVR's headset pose has not changed for 12 s.");
  m.not_responding = true;
  CHECK(StateOf(m).title == "Not responding");
  CHECK(StateOf(m).line == "Restart SteamVR.");
  CHECK(StateOf(m).icon == lhsync::ui::StateIcon::Critical);
  // The reason the app found while no service answers takes the place of Not responding.
  m.no_service = "host_off";
  CHECK(StateOf(m).title == "SteamVR is not running");
  CHECK(StateOf(m).line.empty());
  CHECK(StateOf(m).icon == lhsync::ui::StateIcon::Paused);
  // Set to run with WiVRn and Monado, it is their runtime that is missing.
  m.setup.monado_enabled = true;
  CHECK(StateOf(m).title == "No VR runtime is running");
  CHECK(StateOf(m).line == "Start WiVRn or Monado with its SteamVR Lighthouse driver on, or start SteamVR.");
  m.setup.monado_enabled = false;
  m.no_service = "driver_off";
  CHECK(StateOf(m).title == "Switched off in SteamVR");
  CHECK(StateOf(m).line ==
        "Switch LHSync on under Manage Add-ons in SteamVR's settings, then restart SteamVR.");
  CHECK(StateOf(m).icon == lhsync::ui::StateIcon::Caution);
  m.not_responding = false;
  CHECK(StateOf(m).title != "Switched off in SteamVR");  // a service that answers: its state
  m.no_service.clear();
  m.status.state = "a_state_from_a_later_version";
  CHECK(StateOf(m).title == "Not responding");
  CHECK(Duration(42) == "42 s");
  CHECK(Duration(781) == "13 min");
  CHECK(Duration(7500) == "2 h 5 min");
}

TEST_CASE("status with unknown fields renders every tab") {
  PageModel m = Fixture("status_unknown_fields.json");
  CHECK(m.status.state == "aligned");
  CHECK(m.status.warnings.size() == 2);  // the number 7 is no code
  CHECK(std::isnan(m.status.camera_fps));  // a string where a number belongs
  CHECK(m.status.candidates.empty());
  CHECK(m.status.stations.size() == 1);
  CHECK(m.status.has_origin);
  CHECK(m.Setting("new_setting", true));
  PageApp app;
  RecordingCanvas rc = Rec();
  for (int t = 0; t < 4; t++) {
    app.ui.tab = t;
    Render(rc, app, m);
    CHECK(NoCodesShown(rc));
  }
  app.ui.tab = 0;
  Render(rc, app, m);
  CHECK(rc.FindText("No level source: 2 base stations and no tracker accelerometer."));
  CHECK(rc.FindText("1.0"));
  CHECK_FALSE(rc.FindText("1.0, channel 0"));
  CHECK(rc.FindText("Aligned for 1 h 1 min"));
  app.ui.tab = 1;
  Render(rc, app, m);
  CHECK(rc.FindText("tracker accelerometers"));
}

TEST_CASE("status with missing optional fields renders every tab") {
  PageModel m = Fixture("status_minimal.json");
  CHECK(m.status.received);
  CHECK(StateOf(m).title == "Looking for the headset");
  PageApp app;
  RecordingCanvas rc = Rec();
  for (int t = 0; t < 4; t++) {
    app.ui.tab = t;
    Render(rc, app, m);
    CHECK(NoCodesShown(rc));
  }
  app.ui.tab = 0;
  Render(rc, app, m);
  CHECK(rc.FindText("0 listed"));
  CHECK(FindTextAt(rc, "—", 1200, 299));  // Headset without a headset

  PageModel none;  // no message at all
  Render(rc, app, none);
  CHECK(rc.FindText("Not responding"));
}

TEST_CASE("protocol lines: hello, events, Monado rows") {
  PageModel m = Fixture("session_monado.ndjson");
  CHECK(m.host == "monado");
  CHECK(m.events.size() == 2);
  CHECK(m.status.state == "no_stations");
  CHECK(StateOf(m).line.find("Monado lists 1; 2 are needed.") != std::string::npos);
  PageApp app;
  app.ui.tab = kTabSettings;
  RecordingCanvas rc = Rec();
  Render(rc, app, m);
  CHECK(rc.FindText("Hide devices until aligned") == nullptr);
  CHECK(rc.FindText("Open this window when SteamVR starts") == nullptr);
  CHECK(FindTextAt(rc, "Record every session", 80, 199 + 78 * 2));
  app.ui.tab = kTabDetails;
  app.ui.events_open = true;
  Render(rc, app, m);
  CHECK(rc.FindText("Poses per second"));
  CHECK(rc.FindText("stations.listed count=1 source=monado"));
  CHECK(rc.FindText("Monado"));
  for (int i = 0; i < 20; i++) m.ApplyMessage("{\"type\":\"event\",\"t\":1,\"code\":\"x.y\",\"text\":\"x.y\"}");
  CHECK(m.events.size() == PageModel::kMaxEvents);
  CHECK_FALSE(m.ApplyMessage("not json"));
}

TEST_CASE("commands: protocol lines and actions") {
  Command c;
  c.kind = Command::Set;
  c.key = "record_sessions";
  c.value = "true";
  CHECK(ServiceCommandJson(c, 7) ==
        "{\"type\":\"command\",\"id\":7,\"cmd\":\"set\",\"key\":\"record_sessions\",\"value\":true}");
  c = Command();
  c.kind = Command::Pause;
  c.on = true;
  CHECK(ServiceCommandJson(c, 1) == "{\"type\":\"command\",\"id\":1,\"cmd\":\"pause\",\"on\":true}");
  c = Command();
  c.kind = Command::ChooseHeadset;
  c.id = "auto";
  CHECK(ServiceCommandJson(c, 2) == "{\"type\":\"command\",\"id\":2,\"cmd\":\"choose_headset\",\"headset\":\"auto\"}");
  c = Command();
  c.kind = Command::ResetRoom;
  CHECK(ServiceCommandJson(c, 3) == "{\"type\":\"command\",\"id\":3,\"cmd\":\"reset_room\"}");
  c.kind = Command::UpdateHeadset;
  CHECK(ServiceCommandJson(c, 5) == "{\"type\":\"command\",\"id\":5,\"cmd\":\"update_headset\"}");
  c.kind = Command::OpenLog;
  CHECK(ServiceCommandJson(c, 4).empty());
  CHECK_FALSE(IsServiceCommand(c));

  const char *actions[] = {"cmd:pause:1", "cmd:realign", "cmd:reset_room", "cmd:record:0", "cmd:save_report",
                           "cmd:set:enabled:false", "cmd:choose_headset:28bab817", "cmd:update_headset",
                           "cmd:open_data_folder",
                           "cmd:open_log", "cmd:open_download_page", "cmd:open_modules_folder",
                           "cmd:setup_install:reinstall", "cmd:setup_choose_device:SER-1", "cmd:setup_ssh_install:frame",
                           "cmd:setup_pc_install", "cmd:setup_pc_uninstall", "cmd:setup_monado:1"};
  for (const char *a : actions) {
    Command x;
    REQUIRE_MESSAGE(CommandFromAction(a, x), a);
    CHECK(ActionOf(x) == a);
  }
  Command x;
  CHECK_FALSE(CommandFromAction("tab:1", x));
  CHECK_FALSE(CommandFromAction("cmd:unknown", x));
}

TEST_CASE("modules: rows come from the modules of the model") {
  size_t n = 0;
  const lhsync::HeadsetManifest *list = lhsync::HeadsetManifests(&n);
  std::vector<lhsync::Module> all = lhsync::BuiltinModules(list, n, "2.0.0");
  REQUIRE_FALSE(all.empty());
  PageModel m;
  m.app_version = "2.0.0";
  m.setup.modules = all;
  PageApp app;
  app.ui.tab = kTabModules;
  RecordingCanvas rc = Rec();
  Render(rc, app, m);
  int rows = 0;
  for (auto &mod : all) {
    CHECK(mod.builtin);
    CHECK(mod.version == "2.0.0");
    if (mod.Installable()) {
      CHECK_MESSAGE(rc.FindText(mod.Title()), mod.id);
      rows++;
    } else {
      CHECK_MESSAGE(rc.FindText(mod.Title()) == nullptr, mod.id);
    }
  }
  CHECK(rows >= 2);
  CHECK(rc.FindText("Modules folder") != nullptr);
  // Without modules the tab still holds the row of the modules folder.
  m.setup.modules.clear();
  Render(rc, app, m);
  CHECK(rc.FindText("Modules folder") != nullptr);
}

TEST_CASE("status: the relay object") {
  PageModel m;
  REQUIRE(m.ApplyMessage(
      R"({"type":"status","state":"aligned","relay":{"part":"ready","capture":true,"error":"","hands":2}})"));
  CHECK(m.status.relay_part == "ready");
  CHECK(m.status.relay_capture);
  CHECK(m.status.relay_error.empty());
  CHECK(m.status.relay_hands == 2);
  REQUIRE(m.ApplyMessage(
      R"({"type":"status","state":"aligned","relay":{"part":"offered","capture":false,"error":"no interface"}})"));
  CHECK(m.status.relay_part == "offered");
  CHECK_FALSE(m.status.relay_capture);
  CHECK(m.status.relay_error == "no interface");
  CHECK(m.status.relay_hands == 0);
  REQUIRE(m.ApplyMessage(R"({"type":"status","state":"aligned"})"));  // a service without the relay
  CHECK(m.status.relay_part.empty());
  CHECK_FALSE(m.status.relay_capture);
}
