#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include "platform/shared_memory.h"

namespace lhsync {
namespace platform {

std::string OpenHouseRoomMappingName() { return "openhouse-room-" + std::to_string((unsigned long)getuid()); }

SharedMemoryReader::~SharedMemoryReader() { Close(); }

bool SharedMemoryReader::Open(const std::string &name) {
  Close();
  std::string full = "/" + name;
  int fd = shm_open(full.c_str(), O_RDONLY | O_CLOEXEC, 0);
  if (fd < 0) return false;
  struct stat st {};
  if (fstat(fd, &st) != 0 || st.st_size <= 0) {
    close(fd);
    return false;
  }
  void *p = mmap(nullptr, (size_t)st.st_size, PROT_READ, MAP_SHARED, fd, 0);
  close(fd);
  if (p == MAP_FAILED) return false;
  data_ = p;
  size_ = (size_t)st.st_size;
  return true;
}

void SharedMemoryReader::Close() {
  if (data_) munmap(const_cast<void *>(data_), size_);
  data_ = nullptr;
  size_ = 0;
  handle_ = nullptr;
}

}  // namespace platform
}  // namespace lhsync
