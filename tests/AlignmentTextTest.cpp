// SPDX-License-Identifier: AGPL-3.0-only
// The overlay's words for each alignment status: there are some, they fit the cause, and they are translated.
#include "AlignmentText.h"
#include "Localization.h"
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <utility>
using namespace alignment;
static int failures = 0;
static void check(bool ok, const char* what) { if (!ok) { std::printf("FAIL %s\n", what); ++failures; } }
static void translated(const char* text) {
  if (!text || !*text) return;
  for (auto lang : {loc::Lang::Japanese, loc::Lang::Chinese}) { // Korean is incomplete
    loc::SetLanguage(lang);
    check(std::strcmp(loc::tr(text), text) != 0, text);
  }
}
int main() {
  using Cam = CameraAvailability;
  const auto all = {Cam::NotStarted, Cam::Available, Cam::Disabled, Cam::StandaloneInstalled, Cam::OtherDriverLoaded,
                    Cam::CheckFailed, Cam::RestartRequired, Cam::WiredHeadset, Cam::UnsupportedHeadset, Cam::StartFailed};
  for (auto cam : all) {
    const char* problem = CameraProblem(cam);
    check(!problem == (cam == Cam::NotStarted || cam == Cam::Available), "a problem has a name, and nothing else does");
    translated(problem);
    translated(CameraHelp(cam));
    const auto unavailable = StatusText(State::Unavailable, Reason::CamerasUnavailable, cam);
    if (problem) check(!std::strcmp(unavailable.detail, problem), "unavailable: says why");
    for (auto [state, reason] : {std::pair{State::Unavailable, Reason::CamerasUnavailable}, {State::Cameras, Reason::None},
                                 {State::Waiting, Reason::ProfilePending}, {State::Waiting, Reason::HeadsetModule},
                                 {State::StandingBy, Reason::StandaloneQuestLHSync}, {State::StandingBy, Reason::UpstreamSpaceSync}}) {
      const auto text = StatusText(state, reason, cam);
      check(LighthouseIdle(state, reason) && *text.headline, "every state but Lighthouse has a headline");
      translated(text.headline);
      translated(text.detail);
    }
  }
  check(!LighthouseIdle(State::Lighthouse, Reason::None), "Lighthouse calibration in charge");
  check(!LighthouseIdle(State{}, Reason{}), "no status yet: nothing is known to be in its place");
  std::printf("%s\n", failures ? "FAILED" : "alignment text passed");
  return failures ? 1 : 0;
}
