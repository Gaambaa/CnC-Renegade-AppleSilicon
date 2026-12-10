/*
** Command & Conquer Renegade(tm) - non-Windows port.
** Licensed under the GNU GPL v3, same as the rest of the code base.
**
** DirectInput replacement. Same state tables and per-frame semantics as directinput.cpp
** (DI_BUTTON_HIT / HELD / RELEASED, double clicks, mouse eating), but the input comes from
** the platform layer through the Port_*_Event functions instead of DirectInput devices.
*/
#include "directinput.h"
#include <dinput.h>
#include "debug.h"
#include "timemgr.h"
#include <windows.h>
#include <rebel_window.h>

#include <cstring>
#include <mutex>
#include <vector>

// Button bits (as in directinput.cpp)
#define BUTTON_BIT_DOUBLE 8
#define BUTTON_DOUBLE_THRESHHOLD 0.25f

char DirectInput::DIKeyboardButtons[NUM_KEYBOARD_BUTTONS];
char DirectInput::DIMouseButtons[NUM_MOUSE_BUTTONS];
long DirectInput::DIMouseAxis[NUM_MOUSE_AXIS];
char DirectInput::DIJoystickButtons[NUM_MOUSE_BUTTONS];
float DirectInput::ButtonLastHitTime[NUM_KEYBOARD_BUTTONS];
Vector3 DirectInput::CursorPos(0, 0, 0);
bool DirectInput::EatMouseHeld = false;
bool DirectInput::Captured = false;
void *DirectInput::DirectInputLibrary = NULL;
int DirectInput::LastKeyPressed = 0;

namespace {

struct InputEvent {
  enum Type { KEY, MOUSE_BUTTON, MOUSE_MOTION, MOUSE_WHEEL } type;
  int a;
  int b;
};

std::mutex g_lock;
std::vector<InputEvent> g_events;

void push(InputEvent::Type type, int a, int b) {
  std::lock_guard<std::mutex> guard(g_lock);
  if (g_events.size() < 4096) g_events.push_back({type, a, b});
}

} // namespace

void DirectInput::Port_Key_Event(int dik, bool down) { push(InputEvent::KEY, dik & 0xFF, down); }
void DirectInput::Port_Mouse_Button_Event(int button, bool down) { push(InputEvent::MOUSE_BUTTON, button, down); }
void DirectInput::Port_Mouse_Motion_Event(int dx, int dy) { push(InputEvent::MOUSE_MOTION, dx, dy); }
void DirectInput::Port_Mouse_Wheel_Event(int dz) { push(InputEvent::MOUSE_WHEEL, dz, 0); }

void DirectInput::Init(void) {
  Flush();
  memset(ButtonLastHitTime, 0, sizeof(ButtonLastHitTime));
  Captured = false;
  Acquire();
}

void DirectInput::Shutdown(void) { Unacquire(); }

void DirectInput::Flush(void) {
  memset(DIKeyboardButtons, 0, sizeof(DIKeyboardButtons));
  memset(DIMouseButtons, 0, sizeof(DIMouseButtons));
  memset(DIMouseAxis, 0, sizeof(DIMouseAxis));
  memset(DIJoystickButtons, 0, sizeof(DIJoystickButtons));
}

// Like the original's exclusive DirectInput mouse: while captured, the system cursor is hidden
// and the game moves its own cursor from relative motion (no window edges in mouse-look).
void DirectInput::Acquire(void) {
  if (!Captured) {
    Flush();
    {
      std::lock_guard<std::mutex> guard(g_lock);
      g_events.clear();
    }
    // Start the game's cursor where the system cursor is, as the original did.
    POINT pos;
    if (GetCursorPos(&pos)) {
      CursorPos.X = (float)pos.x;
      CursorPos.Y = (float)pos.y;
    }
    Captured = true;
    Rebel_Set_Mouse_Captured(TRUE);
  }
}

void DirectInput::Unacquire(void) {
  if (Captured) {
    Captured = false;
    Rebel_Set_Mouse_Captured(FALSE);
    // Hand the system cursor back where the game's cursor was.
    SetCursorPos((int)CursorPos.X, (int)CursorPos.Y);
  }
}

void DirectInput::ReadKeyboard(void) {}
void DirectInput::ReadMouse(void) {}
void DirectInput::ReadJoystick(void) {}

void DirectInput::Read(void) {
  std::vector<InputEvent> events;
  {
    std::lock_guard<std::mutex> guard(g_lock);
    events.swap(g_events);
  }
  if (!Captured) return;

  for (int i = 0; i < NUM_KEYBOARD_BUTTONS; i++) DIKeyboardButtons[i] &= DI_BUTTON_HELD;
  for (int i = 0; i < NUM_MOUSE_BUTTONS; i++) DIMouseButtons[i] &= DI_BUTTON_HELD;
  for (int i = 0; i < NUM_MOUSE_AXIS; i++) DIMouseAxis[i] = 0;

  for (const InputEvent &e : events) {
    switch (e.type) {
    case InputEvent::KEY:
      if (e.b) {
        DIKeyboardButtons[e.a] |= DI_BUTTON_HIT | DI_BUTTON_HELD;
        LastKeyPressed = e.a;
      } else {
        DIKeyboardButtons[e.a] |= DI_BUTTON_RELEASED;
        DIKeyboardButtons[e.a] &= ~DI_BUTTON_HELD;
      }
      break;
    case InputEvent::MOUSE_BUTTON:
      if (e.a < 0 || e.a >= NUM_MOUSE_BUTTONS) break;
      if (e.b) {
        DIMouseButtons[e.a] |= DI_BUTTON_HIT | DI_BUTTON_HELD;
      } else {
        DIMouseButtons[e.a] |= DI_BUTTON_RELEASED;
        DIMouseButtons[e.a] &= ~DI_BUTTON_HELD;
        EatMouseHeld = false;
      }
      break;
    case InputEvent::MOUSE_MOTION:
      DIMouseAxis[MOUSE_X_AXIS] += e.a;
      DIMouseAxis[MOUSE_Y_AXIS] += e.b;
      CursorPos[0] += e.a * 2;
      CursorPos[1] += e.b * 2;
      break;
    case InputEvent::MOUSE_WHEEL:
      DIMouseAxis[MOUSE_Z_AXIS] += e.a;
      CursorPos[2] += e.a * 2;
      break;
    }
  }

  // Set dupe keys
  DIKeyboardButtons[DIK_CONTROL] = DIKeyboardButtons[DIK_LCONTROL] | DIKeyboardButtons[DIK_RCONTROL];
  DIKeyboardButtons[DIK_SHIFT] = DIKeyboardButtons[DIK_LSHIFT] | DIKeyboardButtons[DIK_RSHIFT];
  DIKeyboardButtons[DIK_ALT] = DIKeyboardButtons[DIK_LALT] | DIKeyboardButtons[DIK_RALT];
  DIKeyboardButtons[DIK_WIN] = DIKeyboardButtons[DIK_LWIN] | DIKeyboardButtons[DIK_RWIN];

  // "Eat" the left mouse button as necessary
  if (EatMouseHeld) {
    DIMouseButtons[BUTTON_MOUSE_LEFT & 0xFF] &= ~(DI_BUTTON_HELD | DI_BUTTON_HIT);
    DIMouseButtons[BUTTON_MOUSE_LEFT & 0xFF] |= DI_BUTTON_RELEASED;
  }

  Update_Double_Clicks();
}

void DirectInput::Eat_Mouse_Held_States(void) {
  if ((DIMouseButtons[BUTTON_MOUSE_LEFT & 0xFF] & DI_BUTTON_HELD) ||
      (DIMouseButtons[BUTTON_MOUSE_LEFT & 0xFF] & DI_BUTTON_HIT)) {
    EatMouseHeld = true;
  }
}

long DirectInput::Get_Joystick_Axis_State(JoystickAxis) { return 0; }

void DirectInput::Update_Double_Clicks(void) {
  float time_delta = TimeManager::Get_Frame_Real_Seconds();
  for (int index = 0; index < NUM_KEYBOARD_BUTTONS; index++) {
    ButtonLastHitTime[index] += time_delta;
    if (DIKeyboardButtons[index] & DI_BUTTON_HIT) {
      if (ButtonLastHitTime[index] <= BUTTON_DOUBLE_THRESHHOLD) {
        DIKeyboardButtons[index] |= BUTTON_BIT_DOUBLE;
      }
      ButtonLastHitTime[index] = 0;
    }
  }
}
