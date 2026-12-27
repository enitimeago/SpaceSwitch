// Splits a byte stream into lines at '\n' and removes a trailing '\r'. Internal to platform/.
#pragma once
#include <cstddef>
#include <string>

namespace lhsync {
namespace platform {
namespace detail {

class LineSplitter {
 public:
  explicit LineSplitter(size_t max_line) : max_(max_line) {}

  // Calls on_line(const std::string &) for each complete line in data.
  template <class F>
  bool Feed(const char *data, size_t size, F &&on_line) {
    buf_.append(data, size);
    size_t pos = 0;
    for (;;) {
      size_t e = buf_.find('\n', pos);
      if (e == std::string::npos) break;
      size_t len = e - pos;
      if (len > 0 && buf_[e - 1] == '\r') len--;
      if (len > max_) {
        buf_.clear();
        return false;
      }
      on_line(buf_.substr(pos, len));
      pos = e + 1;
    }
    buf_.erase(0, pos);
    if (buf_.size() > max_) {
      buf_.clear();
      return false;
    }
    return true;
  }

  // Next complete line, if any, without feeding bytes.
  bool Next(std::string &line) {
    size_t e = buf_.find('\n');
    if (e == std::string::npos) return false;
    size_t len = e;
    if (len > 0 && buf_[e - 1] == '\r') len--;
    line.assign(buf_, 0, len);
    buf_.erase(0, e + 1);
    return true;
  }
  void Append(const char *data, size_t size) { buf_.append(data, size); }
  size_t pending() const { return buf_.size(); }
  void Clear() { buf_.clear(); }

 private:
  size_t max_;
  std::string buf_;
};

}  // namespace detail
}  // namespace platform
}  // namespace lhsync
