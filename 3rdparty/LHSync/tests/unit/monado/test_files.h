// Fixture paths and temporary folders of the Monado host tests.
#pragma once
#include <stdlib.h>
#include <unistd.h>

#include <cstdio>
#include <string>

namespace lhsync {
namespace monado_test {

inline std::string Fixture(const std::string &name) {
  return std::string(LHSYNC_SOURCE_DIR) + "/tests/fixtures/monado/" + name;
}

// A new empty folder under $TMPDIR (else /tmp), removed with its files by the destructor.
class TempDir {
 public:
  TempDir() {
    const char *t = getenv("TMPDIR");
    std::string tmpl = std::string(t && *t ? t : "/tmp") + "/lhsync-monado-XXXXXX";
    std::string buf = tmpl;
    if (mkdtemp(&buf[0])) path_ = buf;
  }
  ~TempDir() {
    if (path_.empty()) return;
    std::string cmd = "rm -rf '" + path_ + "'";
    if (std::system(cmd.c_str()) != 0) std::fprintf(stderr, "temp folder left: %s\n", path_.c_str());
  }
  TempDir(const TempDir &) = delete;
  TempDir &operator=(const TempDir &) = delete;
  const std::string &path() const { return path_; }

 private:
  std::string path_;
};

}  // namespace monado_test
}  // namespace lhsync
