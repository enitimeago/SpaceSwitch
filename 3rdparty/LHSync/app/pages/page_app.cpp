#include "app/pages/page_app.h"

#include <algorithm>

#include "app/pages/page_util.h"

namespace lhsync {
namespace pages {

using namespace ui;
using namespace ui::theme;

std::string Duration(double s) {
  if (!Has(s) || s < 0) return Str("value.none");
  long n = (long)s;
  if (n < 60) return StrFill("duration.s", {{"n", Fmt("%ld", n)}});
  if (n < 3600) return StrFill("duration.min", {{"n", Fmt("%ld", n / 60)}});
  return StrFill("duration.h", {{"h", Fmt("%ld", n / 3600)}, {"m", Fmt("%ld", (n % 3600) / 60)}});
}

StateView StateOf(const PageModel &m) {
  StateView v;
  const StatusModel &s = m.status;
  std::string code = s.state;
  if (!m.Live()) code = m.no_service.empty() ? "not_responding" : m.no_service;
  if (code == "host_off" && m.setup.monado_enabled) code = "host_off_monado";
  if (code == "acquiring" && s.head == "still") code = "acquiring_still";
  if (code == "acquiring" && s.head == "frozen") code = "acquiring_frozen";
  if (!HasStr("state." + code + ".title")) code = "not_responding";
  v.code = code;
  v.title = Str(("state." + code + ".title").c_str());
  std::string host = HostName(m);
  std::string spots = Has(s.spots_per_s) ? Fmt("%.0f", s.spots_per_s) : std::string(Str("value.none"));
  v.line = StrFill(("state." + code + ".line").c_str(),
                   {{"address", OrNone(s.headset_address)},
                    {"text", OrNone(s.error_text)},
                    {"host", host},
                    {"source", SourceName(s.lighthouse_driver)},
                    {"n", code == "no_stations" ? Fmt("%d", std::max(0, s.stations_listed))
                          : code == "acquiring_frozen" ? Num(s.head_s, 0)
                                                       : spots},
                    {"x", Num(s.median_deg, 2)}});
  if (code == "aligned") v.icon = StateIcon::Success;
  else if (code == "searching" || code == "connecting" || code == "settling" || code.compare(0, 9, "acquiring") == 0)
    v.icon = StateIcon::Progress;
  else if (code == "no_cameras" || code == "no_stations" || code == "driver_off") v.icon = StateIcon::Caution;
  else if (code == "part_error" || code == "not_responding") v.icon = StateIcon::Critical;
  else v.icon = StateIcon::Paused;
  return v;
}

// ---------------------------------------------------------------------------------------------------------------------

namespace {

void BuildHeader(const PageModel &m, const UiState &ui, Canvas &measure, Scene &scene) {
  scene.Add<Label>(Scene::Fixed, measure, kMargin, kTitleBaseline, Str("app.title"), Type::Title, kText);
  scene.Add<Label>(Scene::Fixed, measure, kContentRight, kTitleBaseline, m.app_version, Type::Caption, kTextTertiary,
                   Align::Right);
  scene.Add<Tabs>(Scene::Fixed, measure,
                  std::vector<std::string>{Str("tab.status"), Str("tab.details"), Str("tab.settings"),
                                           Str("tab.modules")},
                  kTabX, kTabBaseline, ui.tab, "tab");
}

void BuildDialog(const PageModel &m, const UiState &ui, Canvas &measure, Scene &scene, float page_h) {
  if (ui.dialog == "reset_room") {
    scene.Add<Dialog>(Scene::Overlay, measure, kPageWidth, page_h, Str("dialog.reset_room.title"),
                      Str("dialog.reset_room.text"), Str("button.reset_room"), "cmd:reset_room",
                      Str("button.cancel"), "dialog:close");
  } else if (m.setup.adb_question) {
    scene.Add<Dialog>(Scene::Overlay, measure, kPageWidth, page_h, Str("dialog.adb_restart.title"),
                      StrFill("dialog.adb_restart.text", {{"a", Fmt("%d", m.setup.adb_server_version)},
                                                          {"b", Fmt("%d", m.setup.adb_client_version)}}),
                      Str("button.restart"), "cmd:setup_adb_restart:1", Str("button.cancel"),
                      "cmd:setup_adb_restart:0");
  }
}

// Removes the UTF-8 sequence before byte offset i; returns the new offset.
size_t PrevChar(const std::string &s, size_t i) {
  if (i == 0) return 0;
  i--;
  while (i > 0 && ((unsigned char)s[i] & 0xC0) == 0x80) i--;
  return i;
}

size_t NextChar(const std::string &s, size_t i) {
  if (i >= s.size()) return s.size();
  i++;
  while (i < s.size() && ((unsigned char)s[i] & 0xC0) == 0x80) i++;
  return i;
}

}  // namespace

Scene PageApp::Build(const PageModel &m, Canvas &measure) {
  for (int pass = 0; pass < 2; pass++) {
    Scene scene;
    scene.scroll.viewport = Rect{0, kScrollTop, kPageWidth, page_h - kScrollTop};
    scene.scroll.offset = ui.scroll[ui.tab];
    BuildHeader(m, ui, measure, scene);
    PageContext c{m, ui, measure, scene, ui.scroll[ui.tab], page_h};
    float bottom = 0;
    switch (ui.tab) {
      case kTabStatus: bottom = BuildStatusPage(c); break;
      case kTabDetails: bottom = BuildDetailsPage(c); break;
      case kTabSettings: bottom = BuildSettingsPage(c); break;
      default: bottom = BuildModulesPage(c); break;
    }
    BuildDialog(m, ui, measure, scene, page_h);
    scene.scroll.content_bottom = bottom;
    scene.scroll.Clamp();
    if (scene.scroll.offset == ui.scroll[ui.tab]) return scene;
    ui.scroll[ui.tab] = scene.scroll.offset;  // rebuild at the clamped offset
  }
  Scene scene;
  return scene;
}

void PageApp::Draw(Canvas &cv, const PageModel &m, double time_s) {
  Scene scene = Build(m, cv);
  DrawState st;
  st.hover_x = ui.hover_x;
  st.hover_y = ui.hover_y;
  st.focus = ui.focus;
  st.time_s = time_s;
  scene.Draw(cv, st, kPage);
}

void PageApp::MouseMove(float x, float y) {
  ui.hover_x = x;
  ui.hover_y = y;
}

void PageApp::MouseLeave() {
  ui.hover_x = ui.hover_y = -1e9f;
  ui.pressed.clear();
}

void PageApp::MouseDown(const PageModel &m, Canvas &measure, float x, float y) {
  Scene scene = Build(m, measure);
  ui.pressed = scene.HitAction(x, y);
}

std::vector<Command> PageApp::MouseUp(const PageModel &m, Canvas &measure, float x, float y) {
  Scene scene = Build(m, measure);
  std::string a = scene.HitAction(x, y);
  bool same = !a.empty() && a == ui.pressed;
  bool modal = scene.HasOverlay();
  ui.pressed.clear();
  if (!same) {
    if (!modal && a.empty()) ui.focus.clear();
    return {};
  }
  if (a.compare(0, 6, "focus:") != 0 && a != "hosts:save") ui.focus.clear();
  // The address box starts from the setting's value.
  if ((a == "focus:hosts" || a == "hosts:save") && !ui.text.count("hosts")) ui.text["hosts"] = HostsText(m);
  return Activate(a);
}

std::vector<Command> PageApp::Click(const PageModel &m, Canvas &measure, float x, float y) {
  MouseDown(m, measure, x, y);
  return MouseUp(m, measure, x, y);
}

void PageApp::Wheel(const PageModel &m, Canvas &measure, float notches) {
  if (!ui.dialog.empty()) return;
  Scene scene = Build(m, measure);
  scene.scroll.Wheel(notches, kWheelStep);
  ui.scroll[ui.tab] = scene.scroll.offset;
}

std::vector<Command> PageApp::KeyDown(const PageModel &m, Canvas &, Key key) {
  if (key == Key::Escape) {
    if (!ui.dialog.empty()) ui.dialog.clear();
    else ui.focus.clear();
    return {};
  }
  if (ui.focus.empty()) return {};
  std::string &t = ui.text[ui.focus];
  ui.caret = std::min(ui.caret, t.size());
  switch (key) {
    case Key::Left: ui.caret = PrevChar(t, ui.caret); break;
    case Key::Right: ui.caret = NextChar(t, ui.caret); break;
    case Key::Home: ui.caret = 0; break;
    case Key::End: ui.caret = t.size(); break;
    case Key::Backspace: {
      size_t p = PrevChar(t, ui.caret);
      t.erase(p, ui.caret - p);
      ui.caret = p;
      break;
    }
    case Key::Delete: {
      size_t n = NextChar(t, ui.caret);
      t.erase(ui.caret, n - ui.caret);
      break;
    }
    case Key::Enter:
      if (ui.focus.compare(0, 4, "ssh.") == 0 && !Trim(t).empty())
        return Activate("cmd:setup_ssh_install:" + ui.focus.substr(4));
      if (ui.focus == "hosts" && m.Live()) return Activate("hosts:save");
      break;
    default:
      break;
  }
  return {};
}

void PageApp::TypeText(const std::string &utf8) {
  if (ui.focus.empty()) return;
  std::string &t = ui.text[ui.focus];
  ui.caret = std::min(ui.caret, t.size());
  std::string clean;
  for (char ch : utf8)
    if ((unsigned char)ch >= 0x20 && ch != 0x7F) clean += ch;
  t.insert(ui.caret, clean);
  ui.caret += clean.size();
}

void PageApp::Paste(const std::string &utf8) {
  size_t e = utf8.find_first_of("\r\n");
  TypeText(Trim(utf8.substr(0, e)));
}

bool PageApp::Animated(const PageModel &m, Canvas &measure) { return Build(m, measure).Animated(); }

Cursor PageApp::CursorAt(const PageModel &m, Canvas &measure, float x, float y) {
  Scene scene = Build(m, measure);
  const Widget *w = scene.HitWidget(x, y);
  if (!w) return Cursor::Arrow;
  if (dynamic_cast<const TextBox *>(w)) return Cursor::IBeam;
  return w->HitAction(x, y).empty() ? Cursor::Arrow : Cursor::Hand;
}

void PageApp::ShowTab(int tab) {
  if (tab < 0 || tab >= kTabCount) return;
  ui.tab = tab;
  ui.focus.clear();
}

std::vector<Command> PageApp::Activate(const std::string &a) {
  std::vector<Command> out;
  if (a.compare(0, 4, "tab:") == 0) {
    ShowTab(atoi(a.c_str() + 4));
  } else if (a == "expand:stations") {
    ui.stations_open = !ui.stations_open;
  } else if (a == "expand:events") {
    ui.events_open = !ui.events_open;
  } else if (a == "expand:headset") {
    ui.headset_open = !ui.headset_open;
  } else if (a == "expand:devices") {
    ui.devices_open = !ui.devices_open;
  } else if (a == "dialog:reset_room") {
    ui.dialog = "reset_room";
  } else if (a == "dialog:close") {
    ui.dialog.clear();
  } else if (a.compare(0, 6, "focus:") == 0) {
    ui.focus = a.substr(6);
    ui.caret = ui.text[ui.focus].size();
  } else if (a == "hosts:save") {
    // The setting `hosts` from the address box; the box shows the setting's value again afterwards.
    Command c;
    c.kind = Command::Set;
    c.key = "hosts";
    c.value = HostsJson(ui.text["hosts"]);
    out.push_back(c);
    ui.text.erase("hosts");
    ui.focus.clear();
  } else {
    Command c;
    if (CommandFromAction(a, c)) {
      if (c.kind == Command::SetupSshInstall) {
        c.arg = Trim(ui.text["ssh." + c.id]);
        if (c.arg.empty()) {  // empty address: the text box gets the keyboard focus
          ui.focus = "ssh." + c.id;
          ui.caret = ui.text[ui.focus].size();
          return out;
        }
      }
      out.push_back(c);
      ui.dialog.clear();
    }
  }
  return out;
}

}  // namespace pages
}  // namespace lhsync
