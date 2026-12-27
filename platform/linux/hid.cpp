// HID on Linux: hidraw.
#include <dirent.h>
#include <fcntl.h>
#include <poll.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>

#include "core/util/files.h"
#include "platform/hid.h"

namespace lhsync {
namespace platform {

namespace {

bool ParseHex(const std::string &s, unsigned long *out) {
  if (s.empty() || s.size() > 8) return false;
  for (char c : s)
    if (!std::isxdigit((unsigned char)c)) return false;
  *out = std::strtoul(s.c_str(), nullptr, 16);
  return true;
}

int Fd(void *handle) { return (int)(intptr_t)handle - 1; }
void *Handle(int fd) { return (void *)(intptr_t)(fd + 1); }

}  // namespace

bool ParseHidUevent(const std::string &text, uint16_t *vendor_id, uint16_t *product_id, std::string *serial) {
  std::string id, uniq;
  bool have_id = false;
  size_t b = 0;
  while (b <= text.size()) {
    size_t e = text.find('\n', b);
    if (e == std::string::npos) e = text.size();
    std::string line = text.substr(b, e - b);
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (line.compare(0, 7, "HID_ID=") == 0) {
      id = line.substr(7);
      have_id = true;
    } else if (line.compare(0, 9, "HID_UNIQ=") == 0) {
      uniq = line.substr(9);
    }
    b = e + 1;
  }
  if (!have_id) return false;
  size_t c1 = id.find(':'), c2 = c1 == std::string::npos ? c1 : id.find(':', c1 + 1);
  if (c2 == std::string::npos) return false;
  unsigned long bus = 0, vid = 0, pid = 0;
  if (!ParseHex(id.substr(0, c1), &bus) || !ParseHex(id.substr(c1 + 1, c2 - c1 - 1), &vid) ||
      !ParseHex(id.substr(c2 + 1), &pid) || vid > 0xFFFF || pid > 0xFFFF)
    return false;
  if (vendor_id) *vendor_id = (uint16_t)vid;
  if (product_id) *product_id = (uint16_t)pid;
  if (serial) *serial = uniq;
  return true;
}

bool HidSupported() { return true; }

std::vector<HidDeviceInfo> HidEnumerate(uint16_t vendor_id) {
  std::vector<HidDeviceInfo> out;
  DIR *d = opendir("/sys/class/hidraw");
  if (!d) return out;
  while (dirent *e = readdir(d)) {
    std::string node = e->d_name;
    if (node.compare(0, 6, "hidraw") != 0) continue;
    std::string text;
    if (!ReadFile("/sys/class/hidraw/" + node + "/device/uevent", text)) continue;
    HidDeviceInfo info;
    if (!ParseHidUevent(text, &info.vendor_id, &info.product_id, &info.serial)) continue;
    if (info.vendor_id != vendor_id) continue;
    info.path = "/dev/" + node;
    out.push_back(info);
  }
  closedir(d);
  std::sort(out.begin(), out.end(), [](const HidDeviceInfo &a, const HidDeviceInfo &b) { return a.path < b.path; });
  return out;
}

HidReader::~HidReader() { Close(); }

bool HidReader::Open(const std::string &path, std::string *error) {
  Close();
  int fd = open(path.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
  if (fd < 0) {
    if (error) *error = std::string("open: ") + std::strerror(errno);
    return false;
  }
  handle_ = Handle(fd);
  return true;
}

int HidReader::Read(uint8_t *buf, size_t size, double timeout_s) {
  if (!handle_) return -1;
  int fd = Fd(handle_);
  uint8_t r[4096];
  for (;;) {
    ssize_t n = read(fd, r, sizeof r);
    if (n > 0) {
      size_t c = (size_t)n < size ? (size_t)n : size;
      std::memcpy(buf, r, c);
      return (int)c;
    }
    if (n == 0) return -1;
    if (errno == EINTR) continue;
    if (errno != EAGAIN && errno != EWOULDBLOCK) return -1;
    pollfd p{fd, POLLIN, 0};
    int ms = timeout_s <= 0 ? 0 : (int)(timeout_s * 1000 + 0.5);
    int k = poll(&p, 1, ms);
    if (k < 0) return errno == EINTR ? 0 : -1;
    if (k == 0) return 0;
    if (p.revents & (POLLERR | POLLHUP | POLLNVAL)) return -1;
  }
}

void HidReader::Close() {
  if (handle_) close(Fd(handle_));
  handle_ = nullptr;
  event_ = nullptr;
}

}  // namespace platform
}  // namespace lhsync
