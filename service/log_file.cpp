#include "service/log_file.h"

#include <ctime>
#include <filesystem>
#include <system_error>

#include "core/util/strings.h"

namespace lhsync {

namespace fs = std::filesystem;

std::string LocalTimeText() {
  time_t t = time(nullptr);
  struct tm tm {};
#ifdef _WIN32
  localtime_s(&tm, &t);
#else
  localtime_r(&t, &tm);
#endif
  char b[32];
  strftime(b, sizeof b, "%Y-%m-%d %H:%M:%S", &tm);
  return b;
}

namespace {

fs::path U8Path(const std::string &s) {
#if defined(__cpp_char8_t)
  return fs::path(std::u8string(s.begin(), s.end()));
#else
  return fs::u8path(s);
#endif
}

}  // namespace

LogFile::~LogFile() { Close(); }

bool LogFile::Open(const std::string &dir) {
  std::lock_guard<std::mutex> g(m_);
  if (f_.is_open()) f_.close();
  path_ = JoinPath(dir, "lhsync.log");
  std::error_code ec;
  uintmax_t n = fs::file_size(U8Path(path_), ec);
  size_ = ec ? 0 : (size_t)n;
  if (size_ >= max_) RotateLocked();
  if (!f_.is_open()) f_.open(U8Path(path_), std::ios::binary | std::ios::app);
  return f_.is_open();
}

void LogFile::Close() {
  std::lock_guard<std::mutex> g(m_);
  if (f_.is_open()) f_.close();
}

void LogFile::RotateLocked() {
  if (f_.is_open()) f_.close();
  std::error_code ec;
  fs::path p = U8Path(path_), old = U8Path(path_ + ".old");
  fs::remove(old, ec);
  fs::rename(p, old, ec);
  f_.clear();
  f_.open(p, std::ios::binary | std::ios::app);
  size_ = 0;
}

void LogFile::Write(const std::string &text) {
  std::string line = LocalTimeText() + " " + text + "\n";
  std::lock_guard<std::mutex> g(m_);
  if (!f_.is_open()) return;
  if (size_ + line.size() > max_) RotateLocked();
  if (!f_.is_open()) return;
  f_.write(line.data(), (std::streamsize)line.size());
  f_.flush();
  size_ += line.size();
}

}  // namespace lhsync
