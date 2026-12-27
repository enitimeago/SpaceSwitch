// Colours and sizes of the page (Windows 11 Settings, WinUI dark theme). Sizes in page units.
#pragma once
#include "ui/canvas.h"

namespace lhsync {
namespace ui {
namespace theme {

// Page.
constexpr float kPageWidth = 1280;
constexpr float kPageHeight = 800;        // dashboard overlay height
constexpr float kMargin = 56;
constexpr float kContentRight = kPageWidth - kMargin;  // 1224
constexpr float kWindowScale = 914.0f / 1280.0f;       // desktop window: effective pixels per unit
constexpr float kWindowWidth = 914;                    // effective pixels
constexpr float kWindowHeight = 571;                   // effective pixels

// Colours.
constexpr Color kPage = Rgb(0x202020);
constexpr Color kCard = Rgb(0x2B2B2B);
constexpr Color kCardStroke = Rgb(0x1D1D1D);
constexpr Color kExpanderContent = Rgb(0x272727);
constexpr Color kText = Rgb(0xFFFFFF);
constexpr Color kTextSecondary = Rgb(0xCCCCCC);
constexpr Color kTextTertiary = Rgb(0x9A9A9A);
constexpr Color kTextDisabled = Rgb(0x7A7A7A);
constexpr Color kAccent = Rgb(0x60CDFF);
constexpr Color kTextOnAccent = Rgb(0x000000);
constexpr Color kSuccess = Rgb(0x6CCB5F);
constexpr Color kCaution = Rgb(0xFCE100);
constexpr Color kCritical = Rgb(0xFF99A4);
constexpr Color kButtonOnCard = Rgb(0x373737);
constexpr Color kButtonOnCardStroke = Rgb(0x454545);
constexpr Color kButtonOnPage = Rgb(0x2D2D2D);
constexpr Color kButtonOnPageStroke = Rgb(0x3A3A3A);
constexpr Color kButtonDisabled = Rgb(0x262626);
constexpr Color kButtonDisabledStroke = Rgb(0x2C2C2C);
constexpr float kHoverLighten = 0.08f;     // pointer over a button: fill mixed with 8 % white
constexpr Color kGlyphOnColor = Rgb(0x1B1B1B);  // check mark, exclamation mark and cross on a coloured disc
constexpr Color kToggleOffStroke = Rgb(0x9E9E9E);
constexpr Color kToggleOffKnob = Rgb(0xCFCFCF);
constexpr Color kTextBoxLine = Rgb(0x9A9A9A);
constexpr Color kStepTodo = Rgb(0x9A9A9A);
constexpr Color kPauseDisc = Rgb(0x9A9A9A);
constexpr Color kSmoke = Rgb(0x000000, 0x4D);  // layer under a dialog
constexpr Color kDialogFooter = Rgb(0x202020);
constexpr Color kScrollBar = Rgb(0x9A9A9A);
// Message bar fills (WinUI InfoBar, dark theme).
constexpr Color kInfoBarInformational = Rgb(0x2B2B2B);
constexpr Color kInfoBarCaution = Rgb(0x433519);
constexpr Color kInfoBarCritical = Rgb(0x442726);

// Header.
constexpr float kTitleBaseline = 72;
constexpr float kTabBaseline = 122;
constexpr float kTabX[4] = {56, 150, 252, 366};
constexpr float kTabBarY = 132;
constexpr float kTabBarWidth = 24;
constexpr float kTabBarHeight = 4;
constexpr float kScrollTop = 140;          // top of the scrolling area
constexpr float kContentTop = 156;         // first card row of Details, Settings and Setup
constexpr float kBottomPadding = 24;       // below the last row when the content scrolls
constexpr float kWheelStep = 96;           // per wheel notch (120 units of WHEEL_DELTA)

// State block (Status tab).
constexpr float kStateIconCx = 84;
constexpr float kStateIconCy = 192;
constexpr float kStateIconRadius = 26;     // 52 across
constexpr float kStateRingRadius = 22;
constexpr float kStateRingWidth = 5;
constexpr float kStateTitleX = 132;
constexpr float kStateTitleBaseline = 186;
constexpr float kStateLineBaseline = 216;
constexpr float kStateButtonY = 170;
constexpr float kStateRowsTop = 256;       // first message bar or card row under the state block
constexpr float kRealignWidth = 113;
constexpr float kPauseWidth = 108;

// Card rows.
constexpr float kRowHeight = 72;
constexpr float kRowGap = 6;
constexpr float kBlockGap = 30;            // between blocks of rows (Setup)
constexpr float kRadius = 6;
constexpr float kIconCx = 40;              // from the card's left edge
constexpr float kRowTextX = 76;            // from the card's left edge, rows with an icon
constexpr float kRowTextXNoIcon = 24;      // from the card's left edge, rows without an icon
constexpr float kRowRightPad = 24;         // value or control to the card's right edge
constexpr float kRowTitleBaseline = 43;    // from the row top
constexpr float kRowTitleBaselineDesc = 31;  // with a description line
constexpr float kRowDescBaseline = 53;
constexpr float kRowControlGap = 16;       // value text to a control on its right
constexpr float kControlGap = 11;          // control to control
constexpr float kIconStroke = 1.7f;

// Expander.
constexpr float kExpanderRowHeight = 48;
constexpr float kExpanderRowBaseline = 31;  // from the content row top
constexpr float kExpanderFooterHeight = 64;  // footer band with one row of controls: 10 above and below a control
constexpr float kChevronRight = 39;         // chevron's left end to the card's right edge
constexpr float kChevronValueRight = 60;    // value text right edge to the card's right edge
constexpr float kStationColumns[4] = {132, 400, 640, 860};  // serial, generation, seen, sightings

// Button.
constexpr float kButtonHeight = 44;
constexpr float kButtonPad = 16;
constexpr float kButtonMinWidth = 100;
constexpr float kButtonBaseline = 29;      // from the button top

// Toggle switch.
constexpr float kToggleWidth = 54;
constexpr float kToggleHeight = 28;
constexpr float kToggleKnobOn = 8.5f;
constexpr float kToggleKnobOff = 7.5f;
constexpr float kToggleKnobInset = 14;     // knob centre to the track's near end
constexpr float kToggleStroke = 1.5f;
constexpr float kToggleLabelGap = 14;      // label right edge to the track

// Step state icon (Setup).
constexpr float kStepRadius = 12;
constexpr float kStepTodoRadius = 11;

// Text box.
constexpr float kTextBoxWidth = 321;
constexpr float kTextBoxPadX = 16;
constexpr float kTextBoxLineInset = 5;

// Radio row.
constexpr float kRadioRadius = 10;
constexpr float kRadioDot = 5;

// Message bar.
constexpr float kMessageBarHeight = 64;
constexpr float kMessageBarBaseline = 39;
constexpr float kMessageIconRadius = 10;

// Dialog.
constexpr float kDialogWidth = 480;
constexpr float kDialogPad = 24;
constexpr float kDialogFooterHeight = 80;

}  // namespace theme
}  // namespace ui
}  // namespace lhsync
