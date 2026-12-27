// Details tab: cards of label and value, the events expander and the Files row.
#include "app/pages/page_util.h"

namespace lhsync {
namespace pages {

using namespace ui;
using namespace ui::theme;

namespace {

using Rows = std::vector<std::pair<std::string, std::string>>;

// A card with a header row and one content row per label and value. Returns the card's height.
float Group(PageContext &c, float y, const char *title, const Rows &rows) {
  Expander &e = c.scene.Add<Expander>(Scene::Content, RowBox(c, y), Str(title), (int)rows.size(), true);
  e.chevron = false;
  for (size_t i = 0; i < rows.size(); i++) {
    float base = e.RowTop((int)i) + kExpanderRowBaseline;
    c.scene.Add<Label>(Scene::Content, c.measure, kMargin + kRowTextXNoIcon, base, rows[i].first, Type::Body, kText);
    c.scene.Add<Label>(Scene::Content, c.measure, kContentRight - kRowRightPad, base, rows[i].second, Type::Body,
                       kTextSecondary, Align::Right);
  }
  return e.TotalHeight();
}

std::string Int(double v) { return Num(v, 0); }

std::string LevelName(const std::string &source) {
  std::string code = "level." + source;
  return HasStr(code) ? std::string(Str(code.c_str())) : OrNone(source);
}

std::string ClockText(double t) {
  if (!Has(t) || t < 0) return Str("value.none");
  long s = (long)t % 86400;
  return Fmt("%02ld:%02ld:%02ld", s / 3600, (s / 60) % 60, s % 60);
}

}  // namespace

float BuildDetailsPage(PageContext &c) {
  const PageModel &m = c.m;
  const StatusModel &s = m.status;
  float y = kContentTop;
  auto next = [&](float h) { y += h + kRowGap; };

  next(Group(c, y, "details.headset",
             {{Str("details.model"), OrNone(s.headset_model)},
              {Str("details.id"), OrNone(s.headset_id)},
              {Str("details.address"), OrNone(s.headset_address)},
              {Str("details.firmware"), OrNone(s.firmware)},
              {Str("details.part"), OrNone(s.part_version)},
              {Str("details.streamer"), OrNone(s.streamer)},
              {Str("details.cameras_used"), s.cameras_used >= 0 ? Fmt("%d", s.cameras_used)
                                                                : std::string(Str("value.none"))}}));

  next(Group(c, y, "details.lighthouse",
             {{Str("details.station_source"), SourceName(s.lighthouse_driver)},
              {Str("details.devices_moved"), s.tracked_devices >= 0 ? Fmt("%d", s.tracked_devices)
                                                                    : std::string(Str("value.none"))}}));

  std::string offset = Str("value.none");
  if (s.t_m.size() >= 3)
    offset = StrFill("value.offset", {{"x", Fmt("%.2f", s.t_m[0])}, {"y", Fmt("%.2f", s.t_m[1])},
                                      {"z", Fmt("%.2f", s.t_m[2])}});
  auto deg = [](double v, int d) {
    return Has(v) ? StrFill("value.deg", {{"n", Fmt("%.*f", d, v)}}) : std::string(Str("value.none"));
  };
  next(Group(c, y, "details.alignment",
             {{Str("details.yaw"), deg(s.yaw_deg, 1)},
              {Str("details.offset"), offset},
              {Str("details.median_error"), deg(s.median_deg, 2)},
              {Str("details.sightings"), Int(s.sightings)},
              {Str("details.settling"), Has(s.settling_cm) ? StrFill("value.cm", {{"n", Fmt("%.1f", s.settling_cm)}})
                                                           : std::string(Str("value.none"))}}));

  std::string delay = Str("value.none");
  if (Has(s.pose_delay_ms))
    delay = StrFill(s.delay_learned ? "value.learned" : "value.not_learned", {{"ms", Fmt("%.1f", s.pose_delay_ms)}});
  auto per_s = [](double v) {
    return Has(v) ? StrFill("value.per_s", {{"n", Fmt("%.0f", v)}}) : std::string(Str("value.none"));
  };
  next(Group(c, y, "details.timing",
             {{Str("details.pose_delay"), delay},
              {Str("details.round_trip"), Has(s.rtt_ms) ? StrFill("value.ms", {{"n", Fmt("%.1f", s.rtt_ms)}})
                                                        : std::string(Str("value.none"))},
              {Str("details.spots"), per_s(s.spots_per_s)},
              {Str("details.sightings_per_s"), per_s(s.sightings_per_s)}}));

  next(Group(c, y, "details.level",
             {{Str("details.level_source"), LevelName(s.level_source)},
              {Str("details.tilt"), deg(s.tilt_deg, 2)},
              {Str("details.spread"), deg(s.level_sd_deg, 2)}}));

  if (m.host == "monado" || (s.has_origin && !s.has_tap)) {
    next(Group(c, y, "details.host",
               {{Str("details.poses_per_s"), Num(s.origin_poses_per_s, 0)},
                {Str("details.offset_writes"), Int(s.origin_offset_writes)}}));
  } else {
    next(Group(c, y, "details.host",
               {{Str("details.tap"), s.has_tap ? std::string(Str(s.tap_installed ? "value.installed"
                                                                                 : "value.not_installed"))
                                               : std::string(Str("value.none"))},
                {Str("details.pose_updates"), Int(s.tap_calls)},
                {Str("details.poses_moved"), Int(s.tap_moved)},
                {Str("details.ns_per_call"), Num(s.tap_ns_per_call, 0)}}));
  }

  // Events, newest first.
  {
    int n = (int)m.events.size();
    Expander &e = c.scene.Add<Expander>(Scene::Content, RowBox(c, y), Str("details.events"), n, c.ui.events_open);
    e.action = "expand:events";
    e.value = StrFill("value.events_count", {{"n", Fmt("%d", n)}});
    if (e.open)
      for (int i = 0; i < n; i++) {
        const EventLine &ev = m.events[(size_t)(n - 1 - i)];
        float base = e.RowTop(i) + kExpanderRowBaseline;
        c.scene.Add<Label>(Scene::Content, c.measure, kMargin + kRowTextXNoIcon, base, ClockText(ev.t), Type::Body,
                           kTextSecondary);
        Label &l = c.scene.Add<Label>(Scene::Content, c.measure, kMargin + kRowTextXNoIcon + 120, base,
                                      ev.text.empty() ? ev.code : ev.text, Type::Body, kText);
        l.clip_right = kContentRight - kRowRightPad;
      }
    next(e.TotalHeight());
  }

  // Files.
  {
    float top = y;
    c.scene.Add<CardRow>(Scene::Content, RowBox(c, top), Str("details.files"));
    std::string t_log = Str("button.open_log"), t_dir = Str("button.open_data_folder");
    float w_log = ButtonWidth(c.measure, t_log), w_dir = ButtonWidth(c.measure, t_dir);
    float right = kContentRight - kRowRightPad;
    c.scene.Add<Button>(Scene::Content, ButtonBoxInRow(right, top - c.scroll, w_log), t_log, Button::OnCard,
                        "cmd:open_log");
    c.scene.Add<Button>(Scene::Content, ButtonBoxInRow(right - w_log - kControlGap, top - c.scroll, w_dir), t_dir,
                        Button::OnCard, "cmd:open_data_folder");
    y = top + kRowHeight;
  }
  return y;
}

}  // namespace pages
}  // namespace lhsync
