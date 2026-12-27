// The page set: header, tabs, the four tabs' pages, the dialog, and the input rules.
#pragma once
#include <map>
#include <string>
#include <vector>

#include "app/pages/command.h"
#include "app/pages/model.h"
#include "ui/widgets.h"

namespace lhsync {
namespace pages {

enum Tab { kTabStatus = 0, kTabDetails = 1, kTabSettings = 2, kTabModules = 3, kTabCount = 4 };

struct UiState {
  int tab = kTabStatus;
  float scroll[kTabCount] = {0, 0, 0, 0};
  bool stations_open = true;
  bool events_open = false;
  bool headset_open = false;   // Settings: headset choice
  bool devices_open = false;   // Modules: device choice
  std::string dialog;          // "reset_room" or empty
  std::map<std::string, std::string> text;  // text box contents by id
  std::string focus;           // id of the focused text box
  size_t caret = 0;            // byte offset in the focused text box
  float hover_x = -1e9f, hover_y = -1e9f;
  std::string pressed;         // action under the pointer when the button went down
};

// State block of the Status tab; also the tray tooltip (title).
struct StateView {
  ui::StateIcon::Kind icon = ui::StateIcon::Paused;
  std::string code;   // strings key stem: "aligned", "acquiring_still", "not_responding", ...
  std::string title;
  std::string line;
};

StateView StateOf(const PageModel &m);

// Text of a duration: "42 s", "13 min", "2 h 5 min".
std::string Duration(double s);

// Builders of each tab's content. Return the page y of the content's end (without the scroll offset).
struct PageContext {
  const PageModel &m;
  const UiState &ui;
  ui::Canvas &measure;
  ui::Scene &scene;
  float scroll;   // offset subtracted from every content y
  float page_h;
};

float BuildStatusPage(PageContext &c);
float BuildDetailsPage(PageContext &c);
float BuildSettingsPage(PageContext &c);
float BuildModulesPage(PageContext &c);

enum class Key { Left, Right, Home, End, Backspace, Delete, Enter, Escape };
enum class Cursor { Arrow, Hand, IBeam };

class PageApp {
 public:
  UiState ui;
  float page_h = 800;  // page height in units: 800 on the overlay; client height / scale in the window

  // The scene of the current tab; clamps the tab's scroll offset to the content.
  ui::Scene Build(const PageModel &m, ui::Canvas &measure);
  void Draw(ui::Canvas &cv, const PageModel &m, double time_s);

  // Input in page units. Each returns the commands the input triggered.
  void MouseMove(float x, float y);
  void MouseLeave();
  void MouseDown(const PageModel &m, ui::Canvas &measure, float x, float y);
  std::vector<Command> MouseUp(const PageModel &m, ui::Canvas &measure, float x, float y);
  std::vector<Command> Click(const PageModel &m, ui::Canvas &measure, float x, float y);
  void Wheel(const PageModel &m, ui::Canvas &measure, float notches);
  std::vector<Command> KeyDown(const PageModel &m, ui::Canvas &measure, Key key);
  void TypeText(const std::string &utf8);
  // Pastes text into the focused text box; line breaks end the pasted text.
  void Paste(const std::string &utf8);

  bool Animated(const PageModel &m, ui::Canvas &measure);
  Cursor CursorAt(const PageModel &m, ui::Canvas &measure, float x, float y);
  void ShowTab(int tab);

 private:
  std::vector<Command> Activate(const std::string &action);
};

}  // namespace pages
}  // namespace lhsync
