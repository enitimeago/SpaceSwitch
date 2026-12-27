#include <windows.h>
#include <setupapi.h>

#include <cstring>
#include <vector>

#include "platform/hid.h"
#include "platform/win/wide.h"

extern "C" {
// hid.dll (hid.lib); declared here; no Windows Driver Kit header is included.
struct LhsyncHiddAttributes {
  ULONG Size;
  USHORT VendorID;
  USHORT ProductID;
  USHORT VersionNumber;
};
void __stdcall HidD_GetHidGuid(GUID *guid);
BOOLEAN __stdcall HidD_GetAttributes(HANDLE device, LhsyncHiddAttributes *attributes);
BOOLEAN __stdcall HidD_GetSerialNumberString(HANDLE device, PVOID buffer, ULONG length);
BOOLEAN __stdcall HidD_SetNumInputBuffers(HANDLE device, ULONG n);
}

namespace lhsync {
namespace platform {

namespace {
constexpr ULONG kInputBuffers = 512;
constexpr DWORD kReportBuffer = 1024;  // bytes; at least the largest input report
}  // namespace

bool HidSupported() { return true; }

std::vector<HidDeviceInfo> HidEnumerate(uint16_t vendor_id) {
  std::vector<HidDeviceInfo> out;
  GUID guid;
  HidD_GetHidGuid(&guid);
  HDEVINFO set = SetupDiGetClassDevsW(&guid, nullptr, nullptr, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
  if (set == INVALID_HANDLE_VALUE) return out;
  SP_DEVICE_INTERFACE_DATA ifd{};
  ifd.cbSize = sizeof ifd;
  for (DWORD i = 0; SetupDiEnumDeviceInterfaces(set, nullptr, &guid, i, &ifd); i++) {
    DWORD need = 0;
    SetupDiGetDeviceInterfaceDetailW(set, &ifd, nullptr, 0, &need, nullptr);
    if (!need) continue;
    std::vector<char> buf(need);
    auto *det = (SP_DEVICE_INTERFACE_DETAIL_DATA_W *)buf.data();
    det->cbSize = sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W);
    if (!SetupDiGetDeviceInterfaceDetailW(set, &ifd, det, need, nullptr, nullptr)) continue;
    std::wstring path = det->DevicePath;
    // Access 0: attribute queries only; works on devices other processes hold open.
    HANDLE h = CreateFileW(path.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) continue;
    LhsyncHiddAttributes attr{};
    attr.Size = sizeof attr;
    if (HidD_GetAttributes(h, &attr) && attr.VendorID == vendor_id) {
      HidDeviceInfo info;
      info.path = win::Utf8(path);
      info.vendor_id = attr.VendorID;
      info.product_id = attr.ProductID;
      wchar_t sn[128] = L"";
      if (HidD_GetSerialNumberString(h, sn, sizeof sn - sizeof(wchar_t))) info.serial = win::Utf8(sn);
      out.push_back(info);
    }
    CloseHandle(h);
  }
  SetupDiDestroyDeviceInfoList(set);
  return out;
}

HidReader::~HidReader() { Close(); }

bool HidReader::Open(const std::string &path, std::string *error) {
  Close();
  HANDLE h = CreateFileW(win::Wide(path).c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                         OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
  if (h == INVALID_HANDLE_VALUE) {
    win::SetError(error, "CreateFile", GetLastError());
    return false;
  }
  HidD_SetNumInputBuffers(h, kInputBuffers);
  handle_ = h;
  event_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
  return true;
}

int HidReader::Read(uint8_t *buf, size_t size, double timeout_s) {
  if (!handle_) return -1;
  HANDLE h = (HANDLE)handle_;
  unsigned char r[kReportBuffer];
  OVERLAPPED ov{};
  ov.hEvent = (HANDLE)event_;
  ResetEvent(ov.hEvent);
  DWORD n = 0;
  if (!ReadFile(h, r, sizeof r, &n, &ov)) {
    if (GetLastError() != ERROR_IO_PENDING) return -1;
    if (WaitForSingleObject(ov.hEvent, win::TimeoutMs(timeout_s)) != WAIT_OBJECT_0) {
      CancelIoEx(h, &ov);
      if (GetOverlappedResult(h, &ov, &n, TRUE) && n > 0) {
        size_t c = n < size ? n : size;
        memcpy(buf, r, c);
        return (int)c;
      }
      return 0;
    }
    if (!GetOverlappedResult(h, &ov, &n, FALSE)) return -1;
  }
  size_t c = n < size ? n : size;
  memcpy(buf, r, c);
  return (int)c;
}

void HidReader::Close() {
  if (handle_) {
    CancelIoEx((HANDLE)handle_, nullptr);
    CloseHandle((HANDLE)handle_);
  }
  if (event_) CloseHandle((HANDLE)event_);
  handle_ = nullptr;
  event_ = nullptr;
}

}  // namespace platform
}  // namespace lhsync
