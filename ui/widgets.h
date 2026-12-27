// Widgets of the page.
#pragma once
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "ui/canvas.h"
#include "ui/icons.h"

namespace lhsync {
namespace ui {

struct DrawState {
  float hover_x = -1e9f, hover_y = -1e9f;  // pointer in page units; far outside the page when absent
  std::string focus;                       // id of the text box with the keyboard focus
  double time_s = 0;                       // animation clock
  bool Hover(const Rect &r) const { return r.Contains(hover_x, hover_y); }
};

class Widget {
 public:
  virtual ~Widget() = default;
  virtual void Draw(Canvas &cv, const DrawState &st) const = 0;
  // true when the point is on the widget and the widget takes clicks.
  virtual bool Hit(float x, float y) const;
  // The action under the point, or "".
  virtual std::string HitAction(float x, float y) const;
  // true while the widget changes with DrawState::time_s.
  virtual bool Animated() const { return false; }

  Rect box;
  std::string action;
  bool enabled = true;
};

// One line of text. box: the line's extent (width from the measured text, height from the type size).
class Label : public Widget {
 public:
  Label(Canvas &measure, float x, float baseline, std::string text, Type type, Color color, Align align = Align::Left);
  void Draw(Canvas &cv, const DrawState &st) const override;

  float x, baseline;
  std::string text;
  Type type;
  Color color;
  Align align;
  float clip_right = 0;  // > 0: text right of this x is not drawn
};

class IconView : public Widget {
 public:
  IconView(Icon icon, float cx, float cy, Color color);
  void Draw(Canvas &cv, const DrawState &st) const override;
  Icon icon;
  float cx, cy;
  Color color;
};

// Card with an optional row icon, a title, an optional description line and an optional value text.
class CardRow : public Widget {
 public:
  CardRow(const Rect &box, std::string title);
  void Draw(Canvas &cv, const DrawState &st) const override;

  bool has_icon = false;
  Icon icon = Icon::Headset;
  bool reserve_icon = false;  // title at the icon row's place; the page draws the icon (a StateIcon)
  std::string title;
  std::string description;
  float description_right = 0;  // > 0: description text right of this x is not drawn
  // Right-aligned at value_right. Without room beside the title it replaces the description.
  std::string value;
  Color value_color;
  float value_right;
};

// Card row with a chevron and content rows of 48 under it when open.
class Expander : public Widget {
 public:
  Expander(const Rect &header, std::string title, int content_rows, bool open);
  void Draw(Canvas &cv, const DrawState &st) const override;
  bool Hit(float x, float y) const override;
  // Height of the card with its content.
  float TotalHeight() const;
  // Top of content row i.
  float RowTop(int i) const;
  // Top of the footer band.
  float FooterTop() const { return RowTop(content_rows); }

  bool has_icon = false;
  Icon icon = Icon::Headset;
  bool reserve_icon = false;  // title at the icon row's place; the page draws the icon
  bool chevron = true;        // false: a card with fixed content rows (no chevron, no action)
  std::string title;
  std::string value;
  int content_rows;
  bool open;
  float footer = 0;
};

class Button : public Widget {
 public:
  enum Style { OnPage, OnCard, Accent };
  Button(const Rect &box, std::string text, Style style, std::string action, bool enabled = true);
  void Draw(Canvas &cv, const DrawState &st) const override;
  std::string text;
  Style style;
};

// Width of a button with this text: text plus 16 on each side, rounded to a whole unit, at least kButtonMinWidth.
float ButtonWidth(Canvas &measure, const std::string &text);

// Toggle switch with its label (`On` / `Off`) left of the track. box: the track (54 x 28).
class ToggleSwitch : public Widget {
 public:
  ToggleSwitch(Canvas &measure, float right, float center_y, bool on, std::string on_text, std::string off_text,
               std::string action, bool enabled = true);
  void Draw(Canvas &cv, const DrawState &st) const override;
  bool Hit(float x, float y) const override;
  bool on;
  std::string on_text, off_text;
  float label_width;
};

// Content row of an expander with a radio button. box: the content row.
class RadioRow : public Widget {
 public:
  RadioRow(const Rect &box, std::string text, std::string detail, bool selected, std::string action);
  void Draw(Canvas &cv, const DrawState &st) const override;
  std::string text, detail;
  bool selected;
};

// Tab bar. HitAction gives "<action>:<index>".
class Tabs : public Widget {
 public:
  Tabs(Canvas &measure, std::vector<std::string> labels, const float *xs, float baseline, int selected,
       std::string action);
  void Draw(Canvas &cv, const DrawState &st) const override;
  bool Hit(float x, float y) const override;
  std::string HitAction(float x, float y) const override;
  // Box of tab i (text extent with the bar).
  Rect TabBox(int i) const;
  // Accent bar under tab i.
  Rect BarBox(int i) const;

  std::vector<std::string> labels;
  std::vector<float> xs, widths;
  float baseline;
  int selected;
};

// Progress ring: a 120-degree arc that turns with time (0.8 turn per second).
class ProgressRing : public Widget {
 public:
  ProgressRing(float cx, float cy, float r, float width, Color color);
  void Draw(Canvas &cv, const DrawState &st) const override;
  bool Animated() const override { return true; }
  float cx, cy, r, width;
  Color color;
};

// State icon: 52 across (state block) or 24 across (Setup step).
class StateIcon : public Widget {
 public:
  enum Kind { Success, Progress, Paused, Caution, Critical, Todo };
  StateIcon(Kind kind, float cx, float cy, bool large);
  void Draw(Canvas &cv, const DrawState &st) const override;
  bool Animated() const override { return kind == Progress; }
  Kind kind;
  float cx, cy;
  bool large;
};

// Message bar: icon disc, text, optional button at the right.
class MessageBar : public Widget {
 public:
  enum Severity { Informational, Caution, Critical };
  MessageBar(Canvas &measure, const Rect &box, Severity severity, std::string text, std::string button_text,
             std::string button_action);
  void Draw(Canvas &cv, const DrawState &st) const override;
  bool Hit(float x, float y) const override;
  std::string HitAction(float x, float y) const override;
  Severity severity;
  std::string text;
  std::unique_ptr<Button> button;
};

// Modal dialog centred on the page: title, wrapped text, accent button and a second button.
class Dialog : public Widget {
 public:
  Dialog(Canvas &measure, float page_w, float page_h, std::string title, const std::string &text,
         std::string primary_text, std::string primary_action, std::string secondary_text,
         std::string secondary_action);
  void Draw(Canvas &cv, const DrawState &st) const override;
  bool Hit(float x, float y) const override;  // true on the whole page: the dialog is modal
  std::string HitAction(float x, float y) const override;
  float page_w, page_h;
  std::string title;
  std::vector<std::string> lines;
  std::unique_ptr<Button> primary, secondary;
};

// Single-line text box. action: "<focus action>"; id: the focus id.
class TextBox : public Widget {
 public:
  TextBox(const Rect &box, std::string id, std::string text, std::string placeholder, size_t caret,
          std::string action);
  void Draw(Canvas &cv, const DrawState &st) const override;
  bool Animated() const override { return has_focus; }  // caret blink
  std::string id, text, placeholder;
  size_t caret;
  bool has_focus = false;  // set by the page; DrawState::focus decides the drawing
};

// Scroll position of a vertical area.
struct ScrollView {
  Rect viewport;
  float content_bottom = 0;  // page y of the content's end, without the offset
  float offset = 0;
  float Max() const;
  void Clamp();
  // notches: wheel notches, positive away from the user (content moves down).
  void Wheel(float notches, float step);
  void DrawBar(Canvas &cv) const;
};

// Lines of text no wider than width; breaks at spaces.
std::vector<std::string> WrapText(Canvas &measure, const std::string &text, Type type, float width);

// Widgets of one page in three layers: fixed (header), content (scrolls, clipped to the viewport) and overlay (dialog).
class Scene {
 public:
  enum Layer { Fixed, Content, Overlay };
  template <class T, class... A>
  T &Add(Layer layer, A &&...args) {
    T *w = new T(std::forward<A>(args)...);
    MutableList(layer).emplace_back(w);
    return *w;
  }
  void Draw(Canvas &cv, const DrawState &st, Color background) const;
  std::string HitAction(float x, float y) const;
  const Widget *HitWidget(float x, float y) const;
  bool Animated() const;
  bool HasOverlay() const { return !overlay_.empty(); }
  const std::vector<std::unique_ptr<Widget>> &List(Layer layer) const;

  ScrollView scroll;

 private:
  std::vector<std::unique_ptr<Widget>> &MutableList(Layer layer);
  std::vector<std::unique_ptr<Widget>> fixed_, content_, overlay_;
};

}  // namespace ui
}  // namespace lhsync
