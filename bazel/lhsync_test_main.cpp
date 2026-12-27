// SPDX-License-Identifier: AGPL-3.0-only
// main of LHSync's unit tests under Bazel, in place of its tests/doctest_main.cpp. They open fixtures relative to
// LHSync's root, which Bazel on Windows only names in a manifest, so this goes there first.
#define DOCTEST_CONFIG_IMPLEMENT
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

#include "third_party/doctest/doctest.h"

int main(int argc, char** argv) {
  const std::string key = "_main/3rdparty/LHSync/VERSION ";
  const char* manifest = std::getenv("RUNFILES_MANIFEST_FILE");
  std::ifstream lines(manifest ? manifest : "");
  std::filesystem::path root;
  for (std::string line; std::getline(lines, line);)
    if (line.rfind(key, 0) == 0) root = std::filesystem::u8path(line.substr(key.size())).parent_path();
  if (root.empty()) {
    std::cerr << "LHSync's VERSION is not in the runfiles manifest; run this with bazel test\n";
    return 1;
  }
  std::filesystem::current_path(root);

  const char* shards = std::getenv("TEST_TOTAL_SHARDS");
  if (!shards) return doctest::Context(argc, argv).run();
  // shard_count: this process runs every shards-th test case.
  if (const char* status = std::getenv("TEST_SHARD_STATUS_FILE")) std::ofstream(status).flush();
  const char* shard = std::getenv("TEST_SHARD_INDEX");
  const int step = std::atoi(shards), cases = static_cast<int>(doctest::detail::getRegisteredTests().size());
  int failed = 0, ran = 0;
  for (int i = std::atoi(shard ? shard : "0") + 1; i <= cases; i += step, ran++) {
    doctest::Context context(argc, argv);
    context.setOption("first", i);
    context.setOption("last", i);
    failed |= context.run();
  }
  std::cout << "shard ran " << ran << " of " << cases << " test cases\n";
  return failed;
}
