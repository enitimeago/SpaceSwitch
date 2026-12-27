// Main of test_platform.
#define DOCTEST_CONFIG_IMPLEMENT
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>

#include "platform/clock.h"
#include "third_party/doctest/doctest.h"

int main(int argc, char **argv) {
  if (argc == 4 && strcmp(argv[1], "--child") == 0) {
    lhsync::platform::SleepMs(atoi(argv[3]));
    std::error_code ec;
    std::string cwd = std::filesystem::current_path(ec).u8string();
    if (FILE *f = fopen(argv[2], "wb")) {
      fprintf(f, "child %s", cwd.c_str());
      fclose(f);
    }
    return 3;
  }
  doctest::Context ctx(argc, argv);
  return ctx.run();
}
