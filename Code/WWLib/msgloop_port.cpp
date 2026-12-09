/*
**	Command & Conquer Renegade(tm)
**	Copyright 2025 Electronic Arts Inc.
**	Copyright 2025 CnC Rebel Developers.
**
**	This program is free software: you can redistribute it and/or modify
**	it under the terms of the GNU General Public License as published by
**	the Free Software Foundation, either version 3 of the License, or
**	(at your option) any later version.
**
**	This program is distributed in the hope that it will be useful,
**	but WITHOUT ANY WARRANTY; without even the implied warranty of
**	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
**	GNU General Public License for more details.
**
**	You should have received a copy of the GNU General Public License
**	along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/

// Message loop for non-Windows platforms. The win32 shim keeps a message queue that the
// platform layer (SDL, through RebelWindowHooks) fills with window, keyboard and mouse
// messages; PeekMessage pumps the OS events. This drains it into the window procedures the
// same way the Win32 loop does. An optional extra pump (Set_Platform_Event_Pump) runs first.

#include "msgloop.h"

bool (*Message_Intercept_Handler)(MSG &msg) = nullptr;

static void (*PlatformEventPump)() = nullptr;

void Set_Platform_Event_Pump(void (*pump)()) { PlatformEventPump = pump; }

void Windows_Message_Handler() {
  if (PlatformEventPump != nullptr) {
    PlatformEventPump();
  }

  MSG msg;
  while (PeekMessage(&msg, nullptr, 0, 0, PM_NOREMOVE)) {
    if (!GetMessage(&msg, nullptr, 0, 0)) {
      return;
    }
    if (Message_Intercept_Handler != nullptr && Message_Intercept_Handler(msg)) {
      continue;
    }
    TranslateMessage(&msg);
    DispatchMessage(&msg);
  }
}

// Modeless dialogs and accelerator tables are Win32 concepts with no equivalent here.
void Add_Modeless_Dialog(HWND) {}
void Remove_Modeless_Dialog(HWND) {}
void Add_Accelerator(HWND, HACCEL) {}
void Remove_Accelerator(HACCEL) {}
