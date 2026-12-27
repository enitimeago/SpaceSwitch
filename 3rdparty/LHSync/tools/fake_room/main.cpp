// lhsync_fake_room <script.json> <mapping-name>
#include <cstdio>
#include <string>

#include "core/util/files.h"
#include "platform/clock.h"
#include "platform/process.h"
#include "tools/fake_room/room_writer.h"

using namespace lhsync;

int main(int argc, char **argv) {
  if (argc != 3) {
    std::fprintf(stderr, "usage: lhsync_fake_room <script.json> <mapping-name>\n");
    return 2;
  }
  std::string text, error;
  fake_room::Script script;
  if (!ReadFile(argv[1], text)) {
    std::fprintf(stderr, "fake_room.script_unreadable\n");
    return 1;
  }
  if (!fake_room::ParseScript(text, &script, &error)) {
    std::fprintf(stderr, "fake_room.script_invalid reason=\"%s\"\n", error.c_str());
    return 1;
  }
  fake_room::RoomWriter writer;
  if (!writer.Create(argv[2], &error)) {
    std::fprintf(stderr, "fake_room.create_failed reason=\"%s\"\n", error.c_str());
    return 3;
  }
  const int64_t self = (int64_t)platform::CurrentPid();
  const double start = platform::MonotonicSeconds();
  double beat = start;
  size_t step = 0;
  bool said = false;
  for (;;) {
    double now = platform::MonotonicSeconds(), t = now - start;
    if (t >= script.end) break;
    while (step + 1 < script.steps.size() && script.steps[step + 1].t <= t) step++;
    const fake_room::ScriptStep &s = script.steps[step];
    if (s.beat && (now - beat >= 0.25 || !said)) beat = now;
    writer.Write(fake_room::RoomOf(s, beat, s.pid ? s.pid : self));
    if (!said) {
      std::printf("ready\n");
      std::fflush(stdout);
      said = true;
    }
    platform::SleepMs(10);
  }
  writer.Close();
  return 0;
}
