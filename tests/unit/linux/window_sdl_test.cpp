// SDL window with SDL's dummy video driver: start, one frame, exit; the headless loop; the executable with --fixture
// and --exit-after-ms.
#include <SDL2/SDL.h>

#include <cstdlib>
#include <string>

#include "app/fixture_host.h"
#include "app/pages/samples.h"
#include "app/window.h"
#include "platform/clock.h"
#include "platform/run.h"
#include "third_party/doctest/doctest.h"

using namespace lhsync;

namespace {

void PushQuit() {
  SDL_Event q;
  q.type = SDL_QUIT;
  SDL_PushEvent(&q);
}

// The video driver of the next RunWindow (SDL_Quit drops the hint). setenv is not enough: when the process starts with
// SDL_VIDEODRIVER set, sdl2-compat 2.32 can stay on that driver.
void NextVideoDriver(const char *name) {
  SDL_SetHintWithPriority("SDL_VIDEODRIVER", name, SDL_HINT_OVERRIDE);
}

}  // namespace

TEST_CASE("window_sdl: starts, draws a frame of the page and exits") {
  NextVideoDriver("dummy");
  FixtureHost host(pages::SampleModel("aligned", "2.0.0"));
  WindowHooks h;
  bool created = false;
  int polls = 0;
  uint32_t pixel = 0;
  int read_rc = -1;
  h.on_created = [&](void *native) { created = native != nullptr; };
  h.on_poll = [&](void *native) {
    if (++polls < 3) return;
    SDL_Renderer *r = SDL_GetRenderer(static_cast<SDL_Window *>(native));
    SDL_Rect one{4, 4, 1, 1};
    if (r) read_rc = SDL_RenderReadPixels(r, &one, SDL_PIXELFORMAT_ARGB8888, &pixel, 4);
    PushQuit();
  };
  double t0 = platform::MonotonicSeconds();
  int rc = RunWindow(host, h);
  CHECK(rc == 0);
  CHECK(created);
  CHECK(polls >= 3);
  CHECK(platform::MonotonicSeconds() - t0 < 5.0);
  REQUIRE(read_rc == 0);
  CHECK((pixel & 0xFFFFFF) == 0x202020);  // the page colour
}

TEST_CASE("window_sdl: without a video device a hidden window runs headless") {
  NextVideoDriver("lhsync-no-such-driver");
  FixtureHost host(pages::SampleModel("aligned", "2.0.0"));
  WindowHooks h;
  h.start_hidden = true;
  int polls = 0;
  bool null_native = true;
  h.on_poll = [&](void *native) {
    if (native) null_native = false;
    if (++polls == 3) PushQuit();
  };
  CHECK(RunWindow(host, h) == 0);
  CHECK(polls >= 3);
  CHECK(null_native);

  WindowHooks shown;
  shown.on_poll = [](void *) { PushQuit(); };
  NextVideoDriver("lhsync-no-such-driver");
  CHECK(RunWindow(host, shown) == 1);
}

#ifdef LHSYNC_APP_PATH
TEST_CASE("window_sdl: lhsync --fixture exits after --exit-after-ms") {
  setenv("SDL_VIDEODRIVER", "dummy", 1);
  double t0 = platform::MonotonicSeconds();
  platform::RunResult r = platform::RunProcess(
      LHSYNC_APP_PATH, {"--fixture", "tests/fixtures/pages/status_aligned.json", "--exit-after-ms", "400"}, 20.0);
  double dt = platform::MonotonicSeconds() - t0;
  REQUIRE(r.started);
  CHECK_FALSE(r.timed_out);
  CHECK(r.exit_code == 0);
  CHECK(dt >= 0.35);
  CHECK(dt < 10.0);
  MESSAGE("output: " << r.output);

  r = platform::RunProcess(LHSYNC_APP_PATH, {"--version"}, 10.0);
  CHECK(r.exit_code == 0);
  CHECK(r.output.find('.') != std::string::npos);
  r = platform::RunProcess(LHSYNC_APP_PATH, {"--no-such-option"}, 10.0);
  CHECK(r.exit_code == 2);
}
#endif
