#include "service/relay_key.h"

#include <filesystem>
#include <fstream>
#include <random>
#include <system_error>

#include "core/util/files.h"
#include "core/util/sha256.h"
#include "core/util/strings.h"

namespace lhsync {

const char kRelayKeyFile[] = "relay.key";

namespace {

namespace fs = std::filesystem;

fs::path U8(const std::string &p) {
#if defined(__cpp_char8_t)
  return fs::path(std::u8string(p.begin(), p.end()));
#else
  return fs::u8path(p);
#endif
}

}  // namespace

bool LoadRelayKey(const std::string &dir, RelayKey &key) {
  std::string text;
  if (!ReadFile(JoinPath(dir, kRelayKeyFile), text)) return false;
  RelayKey k;
  if (!FromHex(Trim(text), k.data(), k.size())) return false;
  key = k;
  return true;
}

bool EnsureRelayKey(const std::string &dir, RelayKey &key) {
  if (LoadRelayKey(dir, key)) return true;
  RelayKey k;
  std::random_device rd;
  for (size_t i = 0; i < k.size(); i += 4) {
    unsigned v = rd();
    for (size_t j = 0; j < 4 && i + j < k.size(); j++) k[i + j] = (uint8_t)(v >> (8 * j));
  }
  // WriteFileAtomic writes <path>.tmp and renames it: that file is made first, empty and for its owner only.
  std::string path = JoinPath(dir, kRelayKeyFile);
  std::error_code ec;
  { std::ofstream made(U8(path + ".tmp"), std::ios::binary | std::ios::trunc); }
  fs::permissions(U8(path + ".tmp"), fs::perms::owner_read | fs::perms::owner_write, fs::perm_options::replace, ec);
  if (ec) {
    fs::remove(U8(path + ".tmp"), ec);
    return false;
  }
  if (!WriteFileAtomic(path, ToHex(k.data(), k.size()) + "\n")) return false;
  key = k;
  return true;
}

}  // namespace lhsync
