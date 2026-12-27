#include "hosts/steamvr/vtable_slot.h"

#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>

#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstring>
#endif

namespace lhsync {

#ifdef _WIN32
bool ExchangeSlot(void **slot, void *expected, void *desired, std::string *error) {
  DWORD old = 0;
  if (!VirtualProtect(slot, sizeof(void *), PAGE_READWRITE, &old)) {
    *error = "VirtualProtect failed, error " + std::to_string(GetLastError());
    return false;
  }
  void *was = InterlockedCompareExchangePointer(slot, desired, expected);
  DWORD tmp = 0;
  VirtualProtect(slot, sizeof(void *), old, &tmp);
  FlushInstructionCache(GetCurrentProcess(), slot, sizeof(void *));
  if (was != expected) {
    *error = "slot changed during the exchange";
    return false;
  }
  return true;
}

bool PinModule(void *address, std::string *error) {
  HMODULE module = nullptr;
  if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN, (LPCWSTR)address,
                          &module)) {
    *error = "GetModuleHandleEx failed, error " + std::to_string(GetLastError());
    return false;
  }
  return true;
}
#else
namespace {

// Protection bits (PROT_*) of the mapping that holds addr, read from /proc/self/maps. false when no mapping holds it.
bool MappingProtection(uintptr_t addr, int *prot) {
  FILE *f = std::fopen("/proc/self/maps", "re");
  if (!f) return false;
  char line[512];
  bool found = false;
  while (std::fgets(line, sizeof line, f)) {
    unsigned long lo = 0, hi = 0;
    char perms[5] = {0};
    if (std::sscanf(line, "%lx-%lx %4s", &lo, &hi, perms) != 3) continue;
    if (addr < lo || addr >= hi) continue;
    *prot = (perms[0] == 'r' ? PROT_READ : 0) | (perms[1] == 'w' ? PROT_WRITE : 0) | (perms[2] == 'x' ? PROT_EXEC : 0);
    found = true;
    break;
  }
  std::fclose(f);
  return found;
}

}  // namespace

bool ExchangeSlot(void **slot, void *expected, void *desired, std::string *error) {
  const uintptr_t page = (uintptr_t)sysconf(_SC_PAGESIZE);
  uintptr_t first = (uintptr_t)slot & ~(page - 1);
  uintptr_t end = ((uintptr_t)slot + sizeof(void *) + page - 1) & ~(page - 1);
  int prot = 0;
  if (!MappingProtection((uintptr_t)slot, &prot)) {
    *error = "slot address is in no mapping of /proc/self/maps";
    return false;
  }
  bool writable = (prot & PROT_WRITE) != 0;
  if (!writable && mprotect((void *)first, end - first, prot | PROT_WRITE) != 0) {
    *error = std::string("mprotect failed: ") + std::strerror(errno);
    return false;
  }
  void *was = expected;
  bool swapped = __atomic_compare_exchange_n(slot, &was, desired, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
  if (!writable) mprotect((void *)first, end - first, prot);
  if (!swapped) {
    *error = "slot changed during the exchange";
    return false;
  }
  return true;
}

// The driver is linked with -z nodelete.
bool PinModule(void *, std::string *) { return true; }
#endif

}  // namespace lhsync
