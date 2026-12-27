// Report: a zip file of stored (uncompressed) entries.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace lhsync {

// CRC-32 (IEEE 802.3, the zip checksum) of size bytes.
uint32_t Crc32(const void *data, size_t size);

// Zip archive in memory: local headers, stored data, central directory, end record.
class ZipWriter {
 public:
  void Add(const std::string &name, const std::string &data);
  // The archive bytes.
  std::string Finish() const;
  size_t entries() const { return entries_.size(); }

 private:
  struct Entry {
    std::string name;
    uint32_t crc = 0, size = 0, offset = 0;
  };
  std::vector<Entry> entries_;
  std::string body_;
};

// One entry of a zip archive as ReadZip finds it.
struct ZipEntry {
  std::string name;
  std::string data;
  bool crc_ok = false;
};
// Reads a zip archive of stored entries through its central directory.
bool ReadZip(const std::string &zip, std::vector<ZipEntry> *out);

}  // namespace lhsync
