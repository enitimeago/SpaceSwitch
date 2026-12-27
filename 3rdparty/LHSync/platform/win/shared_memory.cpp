#include <windows.h>

#include "platform/shared_memory.h"
#include "platform/win/wide.h"

namespace lhsync {
namespace platform {

std::string OpenHouseRoomMappingName() { return "openhouse-room"; }

SharedMemoryReader::~SharedMemoryReader() { Close(); }

bool SharedMemoryReader::Open(const std::string &name) {
  Close();
  std::wstring full = L"Local\\" + win::Wide(name);
  HANDLE m = OpenFileMappingW(FILE_MAP_READ, FALSE, full.c_str());
  if (!m) return false;
  void *view = MapViewOfFile(m, FILE_MAP_READ, 0, 0, 0);
  if (!view) {
    CloseHandle(m);
    return false;
  }
  MEMORY_BASIC_INFORMATION mi{};
  if (VirtualQuery(view, &mi, sizeof mi) == 0) {
    UnmapViewOfFile(view);
    CloseHandle(m);
    return false;
  }
  handle_ = m;
  data_ = view;
  size_ = mi.RegionSize;
  return true;
}

void SharedMemoryReader::Close() {
  if (data_) UnmapViewOfFile(data_);
  if (handle_) CloseHandle((HANDLE)handle_);
  data_ = nullptr;
  handle_ = nullptr;
  size_ = 0;
}

}  // namespace platform
}  // namespace lhsync
