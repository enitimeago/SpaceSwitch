// Helpers shared by the page builders.
#pragma once
#include <algorithm>
#include <cmath>
#include <string>
#include <utility>
#include <vector>

#include "app/pages/page_app.h"
#include "app/pages/strings.h"
#include "core/util/strings.h"
#include "ui/theme.h"

namespace lhsync {
namespace pages {

// v with `decimals` digits after the point; the none text for NaN.
inline std::string Num(double v, int decimals) {
  if (!Has(v)) return Str("value.none");
  return Fmt("%.*f", decimals, v);
}

inline std::string OrNone(const std::string &s) { return s.empty() ? std::string(Str("value.none")) : s; }

inline std::string HostName(const PageModel &m) {
  return Str(m.host == "monado" ? "host.monado" : "host.steamvr");
}

// Name of a station source (`lighthouse.driver` of the status message); the code itself when it has no string.
inline std::string SourceName(const std::string &driver) {
  std::string code = "source." + driver;
  return HasStr(code) ? std::string(Str(code.c_str())) : OrNone(driver);
}

// The addresses of the setting `hosts`, joined by ", ".
inline std::string HostsText(const PageModel &m) {
  std::string out;
  const JVal *hosts = m.status.settings.get("hosts");
  if (!hosts || hosts->t != JVal::Arr) return out;
  for (const JVal &h : hosts->a) {
    if (h.t != JVal::Str || h.s.empty()) continue;
    if (!out.empty()) out += ", ";
    out += h.s;
  }
  return out;
}

// JSON array text of the addresses in `text` (separated by commas, semicolons or white space).
inline std::string HostsJson(const std::string &text) {
  JsonWriter w;
  w.BeginArray();
  std::string cur;
  auto flush = [&] {
    if (!cur.empty()) w.Str(cur);
    cur.clear();
  };
  for (char ch : text) {
    if (ch == ',' || ch == ';' || ch == ' ' || ch == '\t') flush();
    else cur += ch;
  }
  flush();
  w.EndArray();
  return w.str();
}

// Card row box at page y (before the scroll offset).
inline ui::Rect RowBox(const PageContext &c, float y, float h = ui::theme::kRowHeight) {
  return ui::Rect{ui::theme::kMargin, y - c.scroll, ui::theme::kContentRight - ui::theme::kMargin, h};
}

// Button box right-aligned at `right`, vertically centred in a row of height 72 at row_top.
inline ui::Rect ButtonBoxInRow(float right, float row_top, float width) {
  return ui::Rect{right - width, row_top + (ui::theme::kRowHeight - ui::theme::kButtonHeight) / 2, width,
                  ui::theme::kButtonHeight};
}

}  // namespace pages
}  // namespace lhsync
