#include <windows.h>
BOOL WINAPI DllMain(HINSTANCE, DWORD reason, LPVOID) {
  if (reason != DLL_PROCESS_ATTACH) return TRUE;
  using Check = BOOL (*)();
  auto check = reinterpret_cast<Check>(GetProcAddress(GetModuleHandleW(nullptr), "TestNotificationHasRun"));
  // Fail LoadLibrary if notification did not stop publication before DllMain.
  return check && check();
}
