#include "ui/widgets.h"

#include <algorithm>
#include <cmath>

#include "ui/theme.h"

namespace lhsync {
namespace ui {

using namespace theme;

namespace {

// Card fill and its 1-unit outline inside box.
void DrawCard(Canvas &cv, const Rect &box, Color fill, Color stroke, float radius) {
  Rect r = box.Inset(0.5f);
  cv.FillRect(r, radius, fill);
  cv.StrokeRect(r, radius, stroke, 1);
}

// Rectangle with rounded bottom corners only.
Path BottomRounded(float x0, float y0, float x1, float y1, float r) {
  Path p;
  p.MoveTo(x0, y0).LineTo(x1, y0).LineTo(x1, y1 - r).ArcTo(r, r, 0, false, true, x1 - r, y1).LineTo(x0 + r, y1);
  p.ArcTo(r, r, 0, false, true, x0, y1 - r).Close();
  return p;
}

}  // namespace

bool Widget::Hit(float x, float y) const { return enabled && !action.empty() && box.Contains(x, y); }

std::string Widget::HitAction(float x, float y) const { return Hit(x, y) ? action : std::string(); }

// ---------------------------------------------------------------------------------------------------------------------

Label::Label(Canvas &measure, float x_, float baseline_, std::string text_, Type type_, Color color_, Align align_)
    : x(x_), baseline(baseline_), text(std::move(text_)), type(type_), color(color_), align(align_) {
  float w = measure.MeasureText(text, type);
  float left = align == Align::Left ? x : align == Align::Center ? x - w / 2 : x - w;
  float size = TypeSize(type);
  box = Rect{left, baseline - size, w, size * 1.33f};
}

void Label::Draw(Canvas &cv, const DrawState &) const {
  if (clip_right > 0) {
    cv.PushClip(Rect{box.x - 4, box.y - 8, clip_right - box.x + 4, box.h + 16});
    cv.Text(x, baseline, text, type, color, align);
    cv.PopClip();
    return;
  }
  cv.Text(x, baseline, text, type, color, align);
}

IconView::IconView(Icon icon_, float cx_, float cy_, Color color_) : icon(icon_), cx(cx_), cy(cy_), color(color_) {
  box = Rect{cx - 14, cy - 14, 28, 28};
}

void IconView::Draw(Canvas &cv, const DrawState &) const { DrawIcon(cv, icon, cx, cy, color); }

// ---------------------------------------------------------------------------------------------------------------------

namespace {

// Shortens a command's error text to width from the front, one part ("adb: ", "error: ") at a time. The reason is the last
// part.
std::string Reason(Canvas &cv, std::string text, Type type, float width) {
  for (size_t p; cv.MeasureText(text, type) > width && (p = text.find(": ")) != std::string::npos;) text.erase(0, p + 2);
  return text;
}

}  // namespace

CardRow::CardRow(const Rect &box_, std::string title_) : title(std::move(title_)) {
  box = box_;
  value_color = kTextSecondary;
  value_right = box.Right() - kRowRightPad;
}

void CardRow::Draw(Canvas &cv, const DrawState &) const {
  DrawCard(cv, box, kCard, kCardStroke, kRadius);
  if (has_icon) DrawIcon(cv, icon, box.x + kIconCx, box.y + box.h / 2, kText);
  float tx = box.x + ((has_icon || reserve_icon) ? kRowTextX : kRowTextXNoIcon);
  bool beside = value.empty() || tx + cv.MeasureText(title, Type::Body) + kRowControlGap <=
                                     value_right - cv.MeasureText(value, Type::Body);
  const std::string line = beside ? description : Reason(cv, value, Type::Caption, value_right - tx);
  float line_right = beside ? description_right : value_right;
  if (line.empty()) {
    cv.Text(tx, box.y + kRowTitleBaseline, title, Type::Body, kText, Align::Left);
  } else {
    cv.Text(tx, box.y + kRowTitleBaselineDesc, title, Type::Body, kText, Align::Left);
    if (line_right > 0) cv.PushClip(Rect{box.x, box.y, line_right - box.x, box.h});
    cv.Text(tx, box.y + kRowDescBaseline, line, Type::Caption, kTextSecondary, Align::Left);
    if (line_right > 0) cv.PopClip();
  }
  if (beside && !value.empty())
    cv.Text(value_right, box.y + kRowTitleBaseline, value, Type::Body, value_color, Align::Right);
}

// ---------------------------------------------------------------------------------------------------------------------

Expander::Expander(const Rect &header, std::string title_, int content_rows_, bool open_)
    : title(std::move(title_)), content_rows(content_rows_), open(open_) {
  box = header;
}

float Expander::TotalHeight() const {
  return box.h + (open ? kExpanderRowHeight * (float)content_rows + footer : 0.0f);
}

float Expander::RowTop(int i) const { return box.y + box.h + kExpanderRowHeight * (float)i; }

bool Expander::Hit(float x, float y) const { return enabled && !action.empty() && box.Contains(x, y); }

void Expander::Draw(Canvas &cv, const DrawState &) const {
  Rect card{box.x, box.y, box.w, TotalHeight()};
  DrawCard(cv, card, kCard, kCardStroke, kRadius);
  if (open && (content_rows > 0 || footer > 0)) {
    float x0 = box.x + 1, x1 = box.Right() - 1, top = box.Bottom();
    cv.FillPath(BottomRounded(x0, top, x1, card.Bottom() - 0.5f, kRadius - 0.5f), kExpanderContent);
    int lines = content_rows + (footer > 0 ? 1 : 0);
    for (int i = 0; i < lines; i++) {
      float y = top + 0.5f + kExpanderRowHeight * (float)i;
      cv.Line(x0, y, x1, y, kCardStroke, 1);
    }
  }
  if (has_icon) DrawIcon(cv, icon, box.x + kIconCx, box.y + box.h / 2, kText);
  float tx = box.x + ((has_icon || reserve_icon) ? kRowTextX : kRowTextXNoIcon);
  cv.Text(tx, box.y + kRowTitleBaseline, title, Type::Body, kText, Align::Left);
  if (!value.empty())
    cv.Text(box.Right() - (chevron ? kChevronValueRight : kRowRightPad), box.y + kRowTitleBaseline, value, Type::Body,
            kTextSecondary, Align::Right);
  if (chevron)
    DrawIcon(cv, open ? Icon::ChevronUp : Icon::ChevronDown, box.Right() - kChevronRight + 7,
             box.y + box.h / 2 + 0.5f, kTextSecondary);
}

// ---------------------------------------------------------------------------------------------------------------------

Button::Button(const Rect &box_, std::string text_, Style style_, std::string action_, bool enabled_)
    : text(std::move(text_)), style(style_) {
  box = box_;
  action = std::move(action_);
  enabled = enabled_;
}

void Button::Draw(Canvas &cv, const DrawState &st) const {
  bool hover = enabled && st.Hover(box);
  Color text_color = kText;
  if (!enabled) {
    DrawCard(cv, box, kButtonDisabled, kButtonDisabledStroke, kRadius);
    text_color = kTextDisabled;
  } else if (style == Accent) {
    cv.FillRect(box, kRadius, hover ? Lighten(kAccent, kHoverLighten) : kAccent);
    text_color = kTextOnAccent;
  } else {
    Color fill = style == OnCard ? kButtonOnCard : kButtonOnPage;
    Color stroke = style == OnCard ? kButtonOnCardStroke : kButtonOnPageStroke;
    DrawCard(cv, box, hover ? Lighten(fill, kHoverLighten) : fill, stroke, kRadius);
  }
  cv.Text(box.x + box.w / 2, box.y + kButtonBaseline, text, Type::Body, text_color, Align::Center);
}

float ButtonWidth(Canvas &measure, const std::string &text) {
  float w = std::round(measure.MeasureText(text, Type::Body) + 2 * kButtonPad);
  return std::max(kButtonMinWidth, w);
}

// ---------------------------------------------------------------------------------------------------------------------

ToggleSwitch::ToggleSwitch(Canvas &measure, float right, float center_y, bool on_, std::string on_text_,
                           std::string off_text_, std::string action_, bool enabled_)
    : on(on_), on_text(std::move(on_text_)), off_text(std::move(off_text_)) {
  box = Rect{right - kToggleWidth, center_y - kToggleHeight / 2, kToggleWidth, kToggleHeight};
  action = std::move(action_);
  enabled = enabled_;
  label_width = std::max(measure.MeasureText(on_text, Type::Body), measure.MeasureText(off_text, Type::Body));
}

bool ToggleSwitch::Hit(float x, float y) const {
  if (!enabled || action.empty()) return false;
  Rect r{box.x - kToggleLabelGap - label_width, box.y - 8, box.w + kToggleLabelGap + label_width, box.h + 16};
  return r.Contains(x, y);
}

void ToggleSwitch::Draw(Canvas &cv, const DrawState &st) const {
  bool hover = enabled && Hit(st.hover_x, st.hover_y);
  float cy = box.y + box.h / 2;
  if (!enabled) {
    cv.StrokeRect(box.Inset(kToggleStroke / 2), box.h / 2 - kToggleStroke / 2, kTextDisabled, kToggleStroke);
    cv.FillCircle(on ? box.Right() - kToggleKnobInset : box.x + kToggleKnobInset, cy, kToggleKnobOff, kTextDisabled);
  } else if (on) {
    cv.FillRect(box, box.h / 2, hover ? Lighten(kAccent, kHoverLighten) : kAccent);
    cv.FillCircle(box.Right() - kToggleKnobInset, cy, kToggleKnobOn, kTextOnAccent);
  } else {
    if (hover) cv.FillRect(box, box.h / 2, Rgb(0xFFFFFF, 0x0F));
    cv.StrokeRect(box.Inset(kToggleStroke / 2), box.h / 2 - kToggleStroke / 2, kToggleOffStroke, kToggleStroke);
    cv.FillCircle(box.x + kToggleKnobInset, cy, kToggleKnobOff, kToggleOffKnob);
  }
  cv.Text(box.x - kToggleLabelGap, cy + 7, on ? on_text : off_text, Type::Body, enabled ? kText : kTextDisabled,
          Align::Right);
}

// ---------------------------------------------------------------------------------------------------------------------

RadioRow::RadioRow(const Rect &box_, std::string text_, std::string detail_, bool selected_, std::string action_)
    : text(std::move(text_)), detail(std::move(detail_)), selected(selected_) {
  box = box_;
  action = std::move(action_);
}

void RadioRow::Draw(Canvas &cv, const DrawState &st) const {
  if (enabled && st.Hover(box)) cv.FillRect(box.Inset(1), 0, Rgb(0xFFFFFF, 0x08));
  float cx = box.x + kIconCx, cy = box.y + box.h / 2;
  if (selected) {
    cv.FillCircle(cx, cy, kRadioRadius, kAccent);
    cv.FillCircle(cx, cy, kRadioDot, kTextOnAccent);
  } else {
    cv.StrokeCircle(cx, cy, kRadioRadius - 0.75f, kToggleOffStroke, kToggleStroke);
  }
  cv.Text(box.x + kRowTextX, box.y + kExpanderRowBaseline, text, Type::Body, kText, Align::Left);
  if (!detail.empty())
    cv.Text(box.Right() - kRowRightPad, box.y + kExpanderRowBaseline, detail, Type::Body, kTextSecondary,
            Align::Right);
}

// ---------------------------------------------------------------------------------------------------------------------

Tabs::Tabs(Canvas &measure, std::vector<std::string> labels_, const float *xs_, float baseline_, int selected_,
           std::string action_)
    : labels(std::move(labels_)), baseline(baseline_), selected(selected_) {
  action = std::move(action_);
  for (size_t i = 0; i < labels.size(); i++) {
    xs.push_back(xs_[i]);
    widths.push_back(measure.MeasureText(labels[i], Type::Body));
  }
  if (!labels.empty()) box = Rect{xs.front(), baseline - 28, xs.back() + widths.back() - xs.front(), 44};
}

Rect Tabs::TabBox(int i) const {
  return Rect{xs[(size_t)i] - 8, baseline - 28, widths[(size_t)i] + 16, 44};
}

Rect Tabs::BarBox(int i) const {
  float c = xs[(size_t)i] + widths[(size_t)i] / 2;
  return Rect{std::round(c - kTabBarWidth / 2), kTabBarY - kTabBaseline + baseline, kTabBarWidth, kTabBarHeight};
}

bool Tabs::Hit(float x, float y) const {
  for (size_t i = 0; i < labels.size(); i++)
    if (TabBox((int)i).Contains(x, y)) return enabled;
  return false;
}

std::string Tabs::HitAction(float x, float y) const {
  if (!enabled) return std::string();
  for (size_t i = 0; i < labels.size(); i++)
    if (TabBox((int)i).Contains(x, y)) return action + ":" + std::to_string(i);
  return std::string();
}

void Tabs::Draw(Canvas &cv, const DrawState &st) const {
  for (size_t i = 0; i < labels.size(); i++) {
    bool sel = (int)i == selected;
    Color c = sel ? kText : kTextSecondary;
    if (!sel && st.Hover(TabBox((int)i))) c = kText;
    cv.Text(xs[i], baseline, labels[i], Type::Body, c, Align::Left);
  }
  if (selected >= 0 && selected < (int)labels.size()) cv.FillRect(BarBox(selected), kTabBarHeight / 2, kAccent);
}

// ---------------------------------------------------------------------------------------------------------------------

ProgressRing::ProgressRing(float cx_, float cy_, float r_, float width_, Color color_)
    : cx(cx_), cy(cy_), r(r_), width(width_), color(color_) {
  box = Rect{cx - r, cy - r, 2 * r, 2 * r};
}

void ProgressRing::Draw(Canvas &cv, const DrawState &st) const {
  float a0 = -90.0f + (float)std::fmod(st.time_s * 288.0, 360.0);
  cv.StrokeArc(cx, cy, r, a0, a0 + 120.0f, color, width);
}

StateIcon::StateIcon(Kind kind_, float cx_, float cy_, bool large_) : kind(kind_), cx(cx_), cy(cy_), large(large_) {
  float r = large ? kStateIconRadius : kStepRadius;
  box = Rect{cx - r, cy - r, 2 * r, 2 * r};
}

void StateIcon::Draw(Canvas &cv, const DrawState &st) const {
  float r = large ? kStateIconRadius : kStepRadius;
  switch (kind) {
    case Success:
      cv.FillCircle(cx, cy, r, kSuccess);
      DrawIcon(cv, large ? Icon::CheckLarge : Icon::CheckSmall, cx, cy, kGlyphOnColor);
      break;
    case Progress:
      ProgressRing(cx, cy, large ? kStateRingRadius : kStepTodoRadius - 1, large ? kStateRingWidth : 2.5f, kAccent)
          .Draw(cv, st);
      break;
    case Paused:
      cv.FillCircle(cx, cy, r, kPauseDisc);
      if (large) DrawIcon(cv, Icon::Pause, cx, cy, kGlyphOnColor);
      break;
    case Caution:
      cv.FillCircle(cx, cy, r, kCaution);
      DrawIcon(cv, large ? Icon::Exclamation : Icon::ExclamationSmall, cx, cy, kGlyphOnColor);
      break;
    case Critical:
      cv.FillCircle(cx, cy, r, kCritical);
      DrawIcon(cv, large ? Icon::Cross : Icon::CrossSmall, cx, cy, kGlyphOnColor);
      break;
    case Todo:
      cv.StrokeCircle(cx, cy, large ? r - 1 : kStepTodoRadius, kStepTodo, kIconStroke);
      break;
  }
}

// ---------------------------------------------------------------------------------------------------------------------

MessageBar::MessageBar(Canvas &measure, const Rect &box_, Severity severity_, std::string text_,
                       std::string button_text, std::string button_action)
    : severity(severity_), text(std::move(text_)) {
  box = box_;
  if (!button_text.empty()) {
    float w = ButtonWidth(measure, button_text);
    Rect b{box.Right() - kRowRightPad - w, box.y + (box.h - kButtonHeight) / 2, w, kButtonHeight};
    button.reset(new Button(b, std::move(button_text), Button::OnCard, std::move(button_action)));
  }
}

bool MessageBar::Hit(float x, float y) const { return button && button->Hit(x, y); }

std::string MessageBar::HitAction(float x, float y) const {
  return button ? button->HitAction(x, y) : std::string();
}

void MessageBar::Draw(Canvas &cv, const DrawState &st) const {
  Color fill = severity == Caution ? kInfoBarCaution : severity == Critical ? kInfoBarCritical : kInfoBarInformational;
  DrawCard(cv, box, fill, kCardStroke, kRadius);
  float cx = box.x + kIconCx, cy = box.y + box.h / 2;
  if (severity == Caution) {
    cv.FillCircle(cx, cy, kMessageIconRadius, kCaution);
    DrawIcon(cv, Icon::ExclamationSmall, cx, cy, kGlyphOnColor);
  } else if (severity == Critical) {
    cv.FillCircle(cx, cy, kMessageIconRadius, kCritical);
    DrawIcon(cv, Icon::CrossSmall, cx, cy, kGlyphOnColor);
  } else {
    cv.FillCircle(cx, cy, kMessageIconRadius, kAccent);
    DrawIcon(cv, Icon::Info, cx, cy, kGlyphOnColor);
  }
  float right = button ? button->box.x - kRowControlGap : box.Right() - kRowRightPad;
  cv.PushClip(Rect{box.x, box.y, right - box.x, box.h});
  cv.Text(box.x + kRowTextX, box.y + kMessageBarBaseline, text, Type::Body, kText, Align::Left);
  cv.PopClip();
  if (button) button->Draw(cv, st);
}

// ---------------------------------------------------------------------------------------------------------------------

Dialog::Dialog(Canvas &measure, float page_w_, float page_h_, std::string title_, const std::string &text,
               std::string primary_text, std::string primary_action, std::string secondary_text,
               std::string secondary_action)
    : page_w(page_w_), page_h(page_h_), title(std::move(title_)) {
  lines = WrapText(measure, text, Type::Body, kDialogWidth - 2 * kDialogPad);
  float content = kDialogPad + 32 + 16 + 28.0f * (float)lines.size() + kDialogPad;
  float h = content + kDialogFooterHeight;
  box = Rect{std::round((page_w - kDialogWidth) / 2), std::round((page_h - h) / 2), kDialogWidth, h};
  float bw = (kDialogWidth - 2 * kDialogPad - 8) / 2;
  float by = box.Bottom() - kDialogFooterHeight + (kDialogFooterHeight - kButtonHeight) / 2;
  primary.reset(new Button(Rect{box.x + kDialogPad, by, bw, kButtonHeight}, std::move(primary_text), Button::Accent,
                           std::move(primary_action)));
  secondary.reset(new Button(Rect{box.x + kDialogPad + bw + 8, by, bw, kButtonHeight}, std::move(secondary_text),
                             Button::OnCard, std::move(secondary_action)));
}

bool Dialog::Hit(float, float) const { return true; }

std::string Dialog::HitAction(float x, float y) const {
  if (primary->Hit(x, y)) return primary->action;
  if (secondary->Hit(x, y)) return secondary->action;
  return std::string();
}

void Dialog::Draw(Canvas &cv, const DrawState &st) const {
  cv.FillRect(Rect{0, 0, page_w, page_h}, 0, kSmoke);
  Rect r = box.Inset(0.5f);
  cv.FillRect(r, 8, kCard);
  cv.FillPath(BottomRounded(r.x, box.Bottom() - kDialogFooterHeight, r.Right(), r.Bottom(), 8), kDialogFooter);
  cv.StrokeRect(r, 8, kButtonOnCardStroke, 1);
  float y = box.y + kDialogPad + 30;
  cv.Text(box.x + kDialogPad, y, title, Type::StateTitle, kText, Align::Left);
  y += 16 + 28;
  for (auto &l : lines) {
    cv.Text(box.x + kDialogPad, y, l, Type::Body, kText, Align::Left);
    y += 28;
  }
  primary->Draw(cv, st);
  secondary->Draw(cv, st);
}

// ---------------------------------------------------------------------------------------------------------------------

TextBox::TextBox(const Rect &box_, std::string id_, std::string text_, std::string placeholder_, size_t caret_,
                 std::string action_)
    : id(std::move(id_)), text(std::move(text_)), placeholder(std::move(placeholder_)), caret(caret_) {
  box = box_;
  action = std::move(action_);
}

void TextBox::Draw(Canvas &cv, const DrawState &st) const {
  bool focused = !id.empty() && st.focus == id;
  Color fill = kButtonOnCard;
  if (focused) fill = Rgb(0x1F1F1F);
  else if (st.Hover(box)) fill = Lighten(kButtonOnCard, 0.04f);
  DrawCard(cv, box, fill, kButtonOnCardStroke, kRadius);
  if (focused)
    cv.Line(box.x + kTextBoxLineInset, box.Bottom() - 1, box.Right() - kTextBoxLineInset, box.Bottom() - 1, kAccent, 2);
  else
    cv.Line(box.x + kTextBoxLineInset, box.Bottom() - 0.5f, box.Right() - kTextBoxLineInset, box.Bottom() - 0.5f,
            kTextBoxLine, 1);
  // A text longer than the box is shifted left until the caret is in the box.
  float to_caret = cv.MeasureText(text.substr(0, std::min(caret, text.size())), Type::Body);
  float room = box.w - 2 * kTextBoxPadX;
  float tx = box.x + kTextBoxPadX - (focused ? std::max(0.0f, to_caret - room) : 0.0f), base = box.y + kButtonBaseline;
  cv.PushClip(Rect{box.x + 2, box.y + 2, box.w - 4, box.h - 4});
  if (text.empty() && !focused)
    cv.Text(tx, base, placeholder, Type::Body, kTextTertiary, Align::Left);
  else
    cv.Text(tx, base, text, Type::Body, kText, Align::Left);
  if (focused && std::fmod(st.time_s, 1.06) < 0.53) {
    float cxp = tx + to_caret;
    cv.Line(cxp, base - 19, cxp, base + 5, kText, 1.5f);
  }
  cv.PopClip();
}

// ---------------------------------------------------------------------------------------------------------------------

float ScrollView::Max() const {
  return std::max(0.0f, content_bottom + kBottomPadding - viewport.Bottom());
}

void ScrollView::Clamp() { offset = std::min(std::max(offset, 0.0f), Max()); }

void ScrollView::Wheel(float notches, float step) {
  offset -= notches * step;
  Clamp();
}

void ScrollView::DrawBar(Canvas &cv) const {
  float m = Max();
  if (m <= 0 || viewport.h <= 0) return;
  float th = std::max(40.0f, viewport.h * viewport.h / (viewport.h + m));
  float ty = viewport.y + (viewport.h - th) * (offset / m);
  cv.FillRect(Rect{viewport.Right() - 8, ty + 2, 3, th - 4}, 1.5f, kScrollBar);
}

std::vector<std::string> WrapText(Canvas &measure, const std::string &text, Type type, float width) {
  std::vector<std::string> out;
  std::string line;
  size_t i = 0;
  while (i <= text.size()) {
    size_t e = text.find(' ', i);
    if (e == std::string::npos) e = text.size();
    std::string word = text.substr(i, e - i);
    std::string trial = line.empty() ? word : line + " " + word;
    if (!line.empty() && measure.MeasureText(trial, type) > width) {
      out.push_back(line);
      line = word;
    } else {
      line = trial;
    }
    i = e + 1;
  }
  if (!line.empty()) out.push_back(line);
  return out;
}

// ---------------------------------------------------------------------------------------------------------------------

std::vector<std::unique_ptr<Widget>> &Scene::MutableList(Layer layer) {
  return layer == Fixed ? fixed_ : layer == Content ? content_ : overlay_;
}

const std::vector<std::unique_ptr<Widget>> &Scene::List(Layer layer) const {
  return layer == Fixed ? fixed_ : layer == Content ? content_ : overlay_;
}

void Scene::Draw(Canvas &cv, const DrawState &st, Color background) const {
  cv.Clear(background);
  DrawState under = st;
  if (!overlay_.empty()) under.hover_x = under.hover_y = -1e9f;
  for (auto &w : fixed_) w->Draw(cv, under);
  DrawState inner = under;
  if (!scroll.viewport.Contains(inner.hover_x, inner.hover_y)) inner.hover_x = inner.hover_y = -1e9f;
  cv.PushClip(scroll.viewport);
  for (auto &w : content_) w->Draw(cv, inner);
  cv.PopClip();
  scroll.DrawBar(cv);
  for (auto &w : overlay_) w->Draw(cv, st);
}

const Widget *Scene::HitWidget(float x, float y) const {
  for (auto it = overlay_.rbegin(); it != overlay_.rend(); ++it)
    if ((*it)->Hit(x, y)) return it->get();
  if (!overlay_.empty()) return nullptr;
  for (auto it = fixed_.rbegin(); it != fixed_.rend(); ++it)
    if ((*it)->Hit(x, y)) return it->get();
  if (!scroll.viewport.Contains(x, y)) return nullptr;
  for (auto it = content_.rbegin(); it != content_.rend(); ++it)
    if ((*it)->Hit(x, y)) return it->get();
  return nullptr;
}

std::string Scene::HitAction(float x, float y) const {
  const Widget *w = HitWidget(x, y);
  return w ? w->HitAction(x, y) : std::string();
}

bool Scene::Animated() const {
  for (auto *l : {&fixed_, &content_, &overlay_})
    for (auto &w : *l)
      if (w->Animated()) return true;
  return false;
}

}  // namespace ui
}  // namespace lhsync
