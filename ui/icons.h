// Icons as vector parts, relative to the icon centre, in page units.
#pragma once
#include "ui/canvas.h"

namespace lhsync {
namespace ui {

enum class Icon {
  Headset,      // row icon, 26 x 15
  Camera,       // row icon, 26 x 20.5
  BaseStation,  // row icon, 22 x 22
  Alignment,    // row icon, 27 x 27
  Report,       // row icon, 16.5 x 23
  ChevronUp,    // expander open, 14 x 7
  ChevronDown,  // expander closed, 14 x 7
  CheckLarge,   // on the 52 state disc
  CheckSmall,   // on the 24 step disc
  Exclamation,  // on the 52 state disc
  ExclamationSmall,  // on the 24 step disc and the message bar disc
  Cross,        // on the 52 state disc
  CrossSmall,   // on the message bar disc
  Pause,        // on the 52 state disc
  Info,         // on the message bar disc
};

// Line width of the icon's strokes.
float IconStrokeWidth(Icon icon);

// Draws the icon centred at (cx, cy) in colour c.
void DrawIcon(Canvas &cv, Icon icon, float cx, float cy, Color c);

// The application icon (a base station's fan reaching a headset) in the square (x, y, size, size).
void DrawAppIcon(Canvas &cv, float x, float y, float size);

}  // namespace ui
}  // namespace lhsync
