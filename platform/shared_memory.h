// Read-only view of an existing named shared-memory mapping.
#pragma once
#include <cstddef>
#include <string>

namespace lhsync {
namespace platform {

// Name of the OpenHouse room mapping for the current user: "openhouse-room" (Windows), "openhouse-room-<uid>" (Linux).
std::string OpenHouseRoomMappingName();

class SharedMemoryReader {
 public:
  SharedMemoryReader() = default;
  ~SharedMemoryReader();  // Close()
  SharedMemoryReader(const SharedMemoryReader &) = delete;
  SharedMemoryReader &operator=(const SharedMemoryReader &) = delete;

  // Maps the mapping read-only. false when it does not exist or cannot be mapped. An open view is closed first.
  bool Open(const std::string &name);
  void Close();
  bool is_open() const { return data_ != nullptr; }
  const void *data() const { return data_; }
  size_t size() const { return size_; }

 private:
  const void *data_ = nullptr;
  size_t size_ = 0;
  void *handle_ = nullptr;  // Windows: mapping handle
};

}  // namespace platform
}  // namespace lhsync
