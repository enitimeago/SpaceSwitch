// Status tab: state block, message bars, Headset, Cameras, Base stations, Alignment, Report.
#include "app/pages/page_util.h"

namespace lhsync {
namespace pages {

using namespace ui;
using namespace ui::theme;

namespace {

struct BarSpec {
  const char *code;
  MessageBar::Severity severity;
  const char *action;  // button action
};

const BarSpec kBars[] = {
    {"restart_steamvr", MessageBar::Caution, ""},
    {"space_calibrator_loaded", MessageBar::Caution, ""},
    {"origin_offset_changed", MessageBar::Informational, ""},
    {"no_part", MessageBar::Caution, "tab:3"},
    {"part_old", MessageBar::Informational, "tab:3"},
    {"level_none", MessageBar::Caution, ""},
    {"relay_restart", MessageBar::Caution, ""},
    {"update_available", MessageBar::Informational, "cmd:open_download_page"},
};

const BarSpec *FindBar(const std::string &code) {
  for (auto &b : kBars)
    if (code == b.code) return &b;
  return nullptr;
}

std::string GenerationText(int g) {
  if (g == 1) return "1.0";
  if (g == 2) return "2.0";
  return Str("value.none");
}

}  // namespace

float BuildStatusPage(PageContext &c) {
  const PageModel &m = c.m;
  const StatusModel &s = m.status;
  Scene &sc = c.scene;
  const float dy = -c.scroll;

  // State block.
  StateView v = StateOf(m);
  sc.Add<StateIcon>(Scene::Content, v.icon, kStateIconCx, kStateIconCy + dy, true);
  sc.Add<Label>(Scene::Content, c.measure, kStateTitleX, kStateTitleBaseline + dy, v.title, Type::StateTitle, kText);
  Label &line = sc.Add<Label>(Scene::Content, c.measure, kStateTitleX, kStateLineBaseline + dy, v.line, Type::Body,
                              kTextSecondary);
  float pause_x = kContentRight - kPauseWidth;
  float realign_x = pause_x - kControlGap - kRealignWidth;
  line.clip_right = realign_x - kRowControlGap;
  bool live = m.Live();
  bool off = v.code == "no_hmd" || v.code == "lighthouse_hmd" || v.code == "disabled";
  sc.Add<Button>(Scene::Content, Rect{realign_x, kStateButtonY + dy, kRealignWidth, kButtonHeight},
                 Str("button.realign"), Button::OnPage, "cmd:realign", live && !off);
  bool paused = s.state == "paused" || s.paused;
  sc.Add<Button>(Scene::Content, Rect{pause_x, kStateButtonY + dy, kPauseWidth, kButtonHeight},
                 Str(paused ? "button.resume" : "button.pause"), Button::OnPage, paused ? "cmd:pause:0" : "cmd:pause:1",
                 live && (paused || s.has_alignment));

  float y = kStateRowsTop;

  // Message bars, in the order of the status message; the update check adds update_available.
  std::vector<std::string> codes = s.warnings;
  if (!m.update_version.empty() &&
      std::find(codes.begin(), codes.end(), std::string("update_available")) == codes.end())
    codes.push_back("update_available");
  for (const std::string &code : codes) {
    const BarSpec *b = FindBar(code);
    if (!b) continue;
    std::string text = StrFill(("warning." + code + ".text").c_str(),
                               {{"a", OrNone(s.part_version)}, {"b", s.part_ships.empty() ? m.app_version : s.part_ships},
                                {"v", m.update_version}});
    std::string button = Str(("warning." + code + ".button").c_str());
    // A part that updates itself does so from the bar; another one is updated on the Modules tab.
    const char *action = code == "part_old" && s.part_updatable ? "cmd:update_headset" : b->action;
    sc.Add<MessageBar>(Scene::Content, c.measure, RowBox(c, y, kMessageBarHeight), b->severity, text, button, action);
    y += kMessageBarHeight + kRowGap;
  }

  // Headset.
  {
    CardRow &r = sc.Add<CardRow>(Scene::Content, RowBox(c, y), Str("row.headset"));
    r.has_icon = true;
    r.icon = Icon::Headset;
    if (!s.headset_model.empty() || !s.headset_address.empty())
      r.value = StrFill("value.headset", {{"model", OrNone(s.headset_model)}, {"address", OrNone(s.headset_address)}});
    else
      r.value = Str("value.none");
    y += kRowHeight + kRowGap;
  }

  // Cameras.
  {
    CardRow &r = sc.Add<CardRow>(Scene::Content, RowBox(c, y), Str("row.cameras"));
    r.has_icon = true;
    r.icon = Icon::Camera;
    r.value = Has(s.camera_fps) ? StrFill("value.camera_fps", {{"n", Fmt("%.0f", s.camera_fps)}})
                                : std::string(Str("value.none"));
    y += kRowHeight + kRowGap;
  }

  // Base stations.
  {
    int n = (int)s.stations.size();
    Expander &e = sc.Add<Expander>(Scene::Content, RowBox(c, y), Str("row.stations"), n, c.ui.stations_open);
    e.has_icon = true;
    e.icon = Icon::BaseStation;
    e.action = "expand:stations";
    int seen = 0;
    for (auto &st : s.stations)
      if (Has(st.seen_s)) seen++;
    if (s.has_alignment)
      e.value = StrFill("value.stations_seen", {{"a", Fmt("%d", seen)}, {"b", Fmt("%d", n)}});
    else
      e.value = StrFill("value.stations_listed", {{"b", Fmt("%d", n)}});
    if (e.open) {
      for (int i = 0; i < n; i++) {
        const StationInfo &st = s.stations[(size_t)i];
        float base = e.RowTop(i) + kExpanderRowBaseline;
        const float *col = kStationColumns;
        sc.Add<Label>(Scene::Content, c.measure, col[0], base, OrNone(st.serial), Type::Body, kText);
        sc.Add<Label>(Scene::Content, c.measure, col[1], base,
                      st.channel ? StrFill("station.generation", {{"g", GenerationText(st.generation)}, {"c", Fmt("%d", st.channel)}})
                                 : GenerationText(st.generation),
                      Type::Body, kTextSecondary);
        if (!Has(st.seen_s)) {
          sc.Add<Label>(Scene::Content, c.measure, col[2], base, Str("station.not_seen"), Type::Body, kTextTertiary);
        } else {
          std::string seen_text = st.seen_s < 1 ? std::string(Str("station.seen_now"))
                                                : StrFill("station.seen_ago", {{"t", Duration(st.seen_s)}});
          sc.Add<Label>(Scene::Content, c.measure, col[2], base, seen_text, Type::Body, kTextSecondary);
          if (Has(st.support))
            sc.Add<Label>(Scene::Content, c.measure, col[3], base,
                          StrFill("station.sightings", {{"n", Fmt("%.0f", st.support)}}), Type::Body, kTextSecondary);
        }
        if (Has(st.distance_m))
          sc.Add<Label>(Scene::Content, c.measure, kContentRight - kRowRightPad, base,
                        StrFill("station.distance", {{"d", Fmt("%.1f", st.distance_m)}}), Type::Body, kTextSecondary,
                        Align::Right);
      }
    }
    y += e.TotalHeight() + kRowGap;
  }

  // Alignment.
  {
    CardRow &r = sc.Add<CardRow>(Scene::Content, RowBox(c, y), Str("row.alignment"));
    r.has_icon = true;
    r.icon = Icon::Alignment;
    if (Has(s.since_s))
      r.value = StrFill(s.has_alignment ? "value.aligned_for" : "value.searching_for", {{"t", Duration(s.since_s)}});
    else
      r.value = Str("value.none");
    y += kRowHeight + kRowGap;
  }

  // Report.
  {
    CardRow &r = sc.Add<CardRow>(Scene::Content, RowBox(c, y), Str("row.report"));
    r.has_icon = true;
    r.icon = Icon::Report;
    if (c.m.report == PageModel::Report::Saved) r.description = StrFill("row.report.saved", {{"file", c.m.report_file}});
    else r.description = Str(c.m.report == PageModel::Report::Failed ? "row.report.failed" : "row.report.description");
    std::string t = Str("button.save_report");
    float w = ButtonWidth(c.measure, t);
    Rect b = ButtonBoxInRow(kContentRight - kRowRightPad, y - c.scroll, w);
    sc.Add<Button>(Scene::Content, b, t, Button::OnCard, "cmd:save_report", live);
    y += kRowHeight;
  }
  return y;
}

}  // namespace pages
}  // namespace lhsync
