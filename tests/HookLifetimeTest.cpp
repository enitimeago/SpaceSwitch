#include <windows.h>
#include "Hooking.h"
#include <atomic>
#include <thread>
#include <cstdlib>

static Hook<int(*)(int)> hook("lifetime regression");
static std::atomic<bool> entered{false}, forward{false};
static int Detour(int x) {
  entered = true;
  while (!forward.load()) std::this_thread::yield();
  return hook.originalFunc(x);
}
int main() {
  LogFile = stderr;
  if (MH_Initialize() != MH_OK) return 1;
  // An isolated executable target with enough prologue space for the real MinHook.
  auto code = static_cast<unsigned char*>(VirtualAlloc(nullptr, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
  if (!code) return 1;
  const unsigned char body[] = {0x89,0xc8,0x83,0xc0,0x07,0xc3,0x90,0x90,0x90,0x90,0x90,0x90,0x90,0x90};
  memcpy(code, body, sizeof body);
  FlushInstructionCache(GetCurrentProcess(), code, sizeof body);
  void* vtable[] = {code}; void** object = vtable;
  if (!hook.CreateHookInObjectVTable(&object, 0, reinterpret_cast<void*>(&Detour))) return 1;
  int result = 0;
  std::thread callback([&] { result = reinterpret_cast<int(*)(int)>(code)(5); });
  while (!entered.load()) std::this_thread::yield();
  hook.Destroy(); // Production shutdown disables, retaining trampoline memory.
  forward = true;
  callback.join();
  if (result != 12 || hook.originalFunc(10) != 17) return 1;
  if (reinterpret_cast<int(*)(int)>(code)(2) != 9) return 1;
  std::puts("in-flight forwarding after hook shutdown passed");
  // Deliberately leave trampoline allocation to process teardown, as production does.
}
