/*
** Command & Conquer Renegade(tm) - non-Windows port.
** Licensed under the GNU GPL v3, same as the rest of the code base.
**
** Shared by the win32shim sources. Every HANDLE handed out starts with a kind tag so
** CloseHandle/WaitForSingleObject can tell the objects apart.
*/
#pragma once
#include <cstdint>

namespace rebel_shim {

enum class HandleKind : uint32_t {
  File = 0x46494c45,   // 'FILE'
  Event = 0x45564e54,  // 'EVNT'
  Mutex = 0x4d555458,  // 'MUTX'
  Thread = 0x54485244, // 'THRD'
};

struct HandleHeader {
  HandleKind kind;
};

// Implemented in win32shim_sync.cpp: closes events, mutexes and threads. Returns false for
// a handle it does not own.
bool Close_Sync_Handle(void *handle);

} // namespace rebel_shim
