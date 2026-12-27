#include "service/report.h"

#include <cstring>

namespace lhsync {

namespace {

constexpr uint32_t kLocalSig = 0x04034b50;
constexpr uint32_t kCentralSig = 0x02014b50;
constexpr uint32_t kEndSig = 0x06054b50;
constexpr uint16_t kDosDate1980 = (0 << 9) | (1 << 5) | 1;  // 1980-01-01
constexpr uint16_t kUtf8Flag = 1 << 11;

void Put16(std::string &s, uint16_t v) {
  s += (char)(v & 0xff);
  s += (char)(v >> 8);
}

void Put32(std::string &s, uint32_t v) {
  for (int i = 0; i < 4; i++) s += (char)((v >> (8 * i)) & 0xff);
}

uint16_t Get16(const std::string &s, size_t at) {
  return (uint16_t)((unsigned char)s[at] | ((unsigned char)s[at + 1] << 8));
}

uint32_t Get32(const std::string &s, size_t at) {
  uint32_t v = 0;
  for (int i = 3; i >= 0; i--) v = (v << 8) | (unsigned char)s[at + i];
  return v;
}

}  // namespace

uint32_t Crc32(const void *data, size_t size) {
  static uint32_t table[256];
  static bool ready = [] {
    for (uint32_t i = 0; i < 256; i++) {
      uint32_t c = i;
      for (int k = 0; k < 8; k++) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
      table[i] = c;
    }
    return true;
  }();
  (void)ready;
  uint32_t c = 0xFFFFFFFFu;
  const unsigned char *p = static_cast<const unsigned char *>(data);
  for (size_t i = 0; i < size; i++) c = table[(c ^ p[i]) & 0xff] ^ (c >> 8);
  return c ^ 0xFFFFFFFFu;
}

void ZipWriter::Add(const std::string &name, const std::string &data) {
  Entry e;
  e.name = name;
  e.crc = Crc32(data.data(), data.size());
  e.size = (uint32_t)data.size();
  e.offset = (uint32_t)body_.size();
  Put32(body_, kLocalSig);
  Put16(body_, 10);  // version needed: 1.0
  Put16(body_, kUtf8Flag);
  Put16(body_, 0);  // stored
  Put16(body_, 0);  // time 00:00
  Put16(body_, kDosDate1980);
  Put32(body_, e.crc);
  Put32(body_, e.size);
  Put32(body_, e.size);
  Put16(body_, (uint16_t)name.size());
  Put16(body_, 0);
  body_ += name;
  body_ += data;
  entries_.push_back(e);
}

std::string ZipWriter::Finish() const {
  std::string out = body_;
  uint32_t dir_at = (uint32_t)out.size();
  for (const Entry &e : entries_) {
    Put32(out, kCentralSig);
    Put16(out, 20);  // made by: 2.0
    Put16(out, 10);
    Put16(out, kUtf8Flag);
    Put16(out, 0);
    Put16(out, 0);
    Put16(out, kDosDate1980);
    Put32(out, e.crc);
    Put32(out, e.size);
    Put32(out, e.size);
    Put16(out, (uint16_t)e.name.size());
    Put16(out, 0);  // extra
    Put16(out, 0);  // comment
    Put16(out, 0);  // disk
    Put16(out, 0);  // internal attributes
    Put32(out, 0);  // external attributes
    Put32(out, e.offset);
    out += e.name;
  }
  uint32_t dir_size = (uint32_t)out.size() - dir_at;
  Put32(out, kEndSig);
  Put16(out, 0);
  Put16(out, 0);
  Put16(out, (uint16_t)entries_.size());
  Put16(out, (uint16_t)entries_.size());
  Put32(out, dir_size);
  Put32(out, dir_at);
  Put16(out, 0);
  return out;
}

bool ReadZip(const std::string &zip, std::vector<ZipEntry> *out) {
  out->clear();
  if (zip.size() < 22) return false;
  size_t end = std::string::npos;
  for (size_t i = zip.size() - 22 + 1; i-- > 0;) {
    if (Get32(zip, i) == kEndSig) {
      end = i;
      break;
    }
  }
  if (end == std::string::npos) return false;
  uint16_t count = Get16(zip, end + 10);
  size_t at = Get32(zip, end + 16);
  for (uint16_t k = 0; k < count; k++) {
    if (at + 46 > zip.size() || Get32(zip, at) != kCentralSig) return false;
    uint16_t method = Get16(zip, at + 10);
    uint32_t crc = Get32(zip, at + 16);
    uint32_t size = Get32(zip, at + 20);
    uint16_t nlen = Get16(zip, at + 28), xlen = Get16(zip, at + 30), clen = Get16(zip, at + 32);
    uint32_t local = Get32(zip, at + 42);
    if (method != 0 || at + 46 + nlen > zip.size()) return false;
    ZipEntry e;
    e.name = zip.substr(at + 46, nlen);
    if (local + 30 > zip.size() || Get32(zip, local) != kLocalSig) return false;
    size_t data_at = local + 30 + Get16(zip, local + 26) + Get16(zip, local + 28);
    if (data_at + size > zip.size()) return false;
    e.data = zip.substr(data_at, size);
    e.crc_ok = Crc32(e.data.data(), e.data.size()) == crc;
    out->push_back(std::move(e));
    at += 46 + nlen + xlen + clen;
  }
  return true;
}

}  // namespace lhsync
