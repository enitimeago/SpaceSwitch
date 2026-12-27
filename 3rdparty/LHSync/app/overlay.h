// SteamVR dashboard overlay: the page set in the SteamVR dashboard (texture: overlay_surface.h).
#pragma once
#include <cstdint>
#include <memory>
#include <vector>

namespace lhsync {

class ServiceHost;

namespace overlay {

constexpr const char *kKey = "lhsync.dashboard";
constexpr const char *kName = "LHSync";
constexpr float kWidthMeters = 2.4f;
constexpr int kThumbSize = 256;      // px
constexpr double kInitRetryS = 5.0;  // s between connection attempts to SteamVR
constexpr double kInputFrameS = 1.0 / 30.0;  // s, shortest time between two drawings
constexpr double kRefreshS = 0.25;   // s, longest time between two drawings while visible

// OpenVR event types (VREvent_* of openvr.h); overlay.cpp checks them against the header.
constexpr uint32_t kEvMouseMove = 300;
constexpr uint32_t kEvMouseButtonDown = 301;
constexpr uint32_t kEvMouseButtonUp = 302;
constexpr uint32_t kEvFocusLeave = 304;
constexpr uint32_t kEvScrollDiscrete = 305;
constexpr uint32_t kEvScrollSmooth = 309;
constexpr uint32_t kEvOverlayShown = 500;
constexpr uint32_t kEvOverlayHidden = 501;
constexpr uint32_t kEvQuit = 700;

struct TextureSize {
  int width = 0, height = 0;
};
// Texture of the page: 1 pixel per page unit.
TextureSize PageTextureSize();

enum class InputKind { None, Move, Down, Up, Scroll, Leave, Shown, Hidden, Quit };
struct Input {
  InputKind kind = InputKind::None;
  float x = 0, y = 0;   // page units, from the top left
  float notches = 0;    // scroll: wheel notches, positive away from the user
};
// An overlay event in page terms. Mouse coordinates arrive in texture pixels with y from the bottom.
Input MapEvent(uint32_t type, float mouse_x, float mouse_y, float scroll_y, float texture_height);

// Drawing schedule: input or a model change draws at most every kInputFrameS; a visible overlay draws at least every
// kRefreshS; a hidden overlay does not draw.
bool DrawDue(double now_s, double last_draw_s, bool visible, bool dirty);
// true when kInitRetryS passed since the last connection attempt.
bool InitDue(double now_s, double last_attempt_s);

// B G R A with premultiplied alpha into R G B A with straight alpha.
void BgraToRgba(const std::vector<uint8_t> &bgra, std::vector<uint8_t> &rgba);

class Overlay {
 public:
  Overlay();
  ~Overlay();  // Shutdown()
  Overlay(const Overlay &) = delete;
  Overlay &operator=(const Overlay &) = delete;

  // UI thread, every 33 ms.
  void Tick(ServiceHost &host, bool allowed);
  void Shutdown();
  bool connected() const;

  struct Impl;

 private:
  std::unique_ptr<Impl> impl_;
};

}  // namespace overlay
}  // namespace lhsync
