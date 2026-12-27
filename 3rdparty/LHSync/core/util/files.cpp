#include "core/util/files.h"

#include <filesystem>
#include <fstream>
#include <iterator>
#include <system_error>
#include <utility>

namespace lhsync {

namespace fs = std::filesystem;

namespace {

fs::path U8(const std::string &p) {
#if defined(__cpp_char8_t)
  return fs::path(std::u8string(p.begin(), p.end()));
#else
  return fs::u8path(p);
#endif
}

}  // namespace

bool ReadFile(const std::string &path, std::string &out) {
  std::ifstream f(U8(path), std::ios::binary);
  if (!f) return false;
  std::string data((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
  if (f.bad()) return false;
  out = std::move(data);
  return true;
}

bool WriteFileAtomic(const std::string &path, const std::string &text) {
  fs::path target = U8(path);
  fs::path tmp = U8(path + ".tmp");
  {
    std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
    if (!f) return false;
    f.write(text.data(), (std::streamsize)text.size());
    f.flush();
    if (!f) {
      f.close();
      std::error_code ec;
      fs::remove(tmp, ec);
      return false;
    }
  }
  std::error_code ec;
  fs::rename(tmp, target, ec);
  if (ec) {
    std::error_code ec2;
    fs::remove(tmp, ec2);
    return false;
  }
  return true;
}

std::FILE *OpenForWriting(const std::string &path) {
#ifdef _WIN32
  return _wfopen(U8(path).c_str(), L"wb");
#else
  return std::fopen(path.c_str(), "wb");
#endif
}

std::string InvalidPath(const std::string &path) { return path + ".invalid"; }

bool RenameInvalid(const std::string &path) {
  std::error_code ec;
  fs::path from = U8(path);
  if (!fs::exists(from, ec)) return false;
  fs::rename(from, U8(InvalidPath(path)), ec);
  return !ec;
}

bool FileExists(const std::string &path) {
  std::error_code ec;
  return fs::exists(U8(path), ec);
}

}  // namespace lhsync
