/*
** Command & Conquer Renegade(tm) - non-Windows port.
** Licensed under the GNU GPL v3, same as the rest of the code base.
**
** Program entry point and SDL3 platform layer.
**
** The game is a Win32 program: it creates a window with CreateWindowEx, pumps messages and
** reads the mouse/keyboard through DirectInput. The Win32 shim (win32shim_user.cpp) keeps
** those calls working; this file makes the real window through RebelWindowHooks and turns
** SDL events into the WM_* messages and DirectInput events the game expects. Then it calls
** the game's own WinMain.
**
** Usage: Renegade [--game-dir <folder with data/always.dat>] [game options...]
**        or set REBEL_GAME_DIR.
*/
#include <SDL3/SDL.h>

#include <algorithm>
#include <SDL3/SDL_vulkan.h>

#include <windows.h>

#include <dinput.h>

#include "directinput.h"

#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

#include <unistd.h>
#include <sys/stat.h>
#include <fstream>

int PASCAL WinMain(HINSTANCE hInstance, HINSTANCE hPrevInstance, LPSTR lpCmdLine, int nCmdShow);

#ifndef MK_LBUTTON
#define MK_LBUTTON 0x0001
#define MK_RBUTTON 0x0002
#define MK_SHIFT 0x0004
#define MK_CONTROL 0x0008
#define MK_MBUTTON 0x0010
#endif

namespace {

bool g_vulkan_available = false;
std::unordered_map<SDL_WindowID, HWND> g_windows;
HWND g_focus_hwnd = nullptr;

HWND Hwnd_For(SDL_WindowID id) {
  auto it = g_windows.find(id);
  if (it != g_windows.end()) return it->second;
  return g_focus_hwnd;
}

/* ---------------------------------------------------------------- window size and scaling */

// The size the game renders at (its client size). The real window may differ: fullscreen,
// resized by the user, or shrunk to fit the display. DXVK scales the picture to the window;
// mouse positions are scaled back here.
struct LogicalSize {
  int w = 800, h = 600;
};
std::unordered_map<SDL_WindowID, LogicalSize> g_logical;

LogicalSize Logical_For(SDL_WindowID id) {
  auto it = g_logical.find(id);
  return it != g_logical.end() ? it->second : LogicalSize();
}

void Window_To_Game(SDL_WindowID id, float x, float y, int &gx, int &gy) {
  SDL_Window *window = SDL_GetWindowFromID(id);
  LogicalSize l = Logical_For(id);
  int ww = 0, wh = 0;
  if (window) SDL_GetWindowSize(window, &ww, &wh);
  if (ww > 0 && wh > 0) {
    x = x * (float)l.w / (float)ww;
    y = y * (float)l.h / (float)wh;
  }
  gx = std::clamp((int)std::lround(x), 0, std::max(0, l.w - 1));
  gy = std::clamp((int)std::lround(y), 0, std::max(0, l.h - 1));
}

// DirectInput has the mouse (see Hook_Set_Mouse_Captured): relative mode on the active window.
bool g_mouse_captured = false;

void Apply_Mouse_Capture() {
  SDL_Window *window = g_focus_hwnd ? static_cast<SDL_Window *>(Rebel_Get_Platform_Window(g_focus_hwnd)) : nullptr;
  if (window) SDL_SetWindowRelativeMouseMode(window, g_mouse_captured);
}

// Where the mouse is in game coordinates. While captured the system pointer is hidden and
// does not move with the game's cursor, so the game's own cursor is the position.
void Mouse_Game_Pos(SDL_WindowID id, float x, float y, int &gx, int &gy) {
  if (g_mouse_captured) {
    Vector3 pos;
    DirectInput::Get_Cursor_Pos(&pos);
    gx = (int)pos.X;
    gy = (int)pos.Y;
    return;
  }
  Window_To_Game(id, x, y, gx, gy);
}

// Windowed: the game's size, made smaller (same aspect) if it does not fit the display.
void Fit_Window(SDL_Window *window, int w, int h) {
  if (!window || w <= 0 || h <= 0) return;
  SDL_Rect usable;
  SDL_DisplayID display = SDL_GetDisplayForWindow(window);
  if (!display) display = SDL_GetPrimaryDisplay();
  if (SDL_GetDisplayUsableBounds(display, &usable)) {
    const int max_w = usable.w, max_h = usable.h - 28; // leave room for the title bar
    if (w > max_w || h > max_h) {
      const double scale = std::min((double)max_w / w, (double)max_h / h);
      w = std::max(320, (int)(w * scale));
      h = std::max(240, (int)(h * scale));
    }
  }
  SDL_SetWindowSize(window, w, h);
  SDL_SetWindowPosition(window, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
}

void Toggle_Fullscreen(SDL_Window *window) {
  if (!window) return;
  const bool fullscreen = (SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN) != 0;
  SDL_SetWindowFullscreenMode(window, nullptr); // desktop fullscreen: no display mode change
  SDL_SetWindowFullscreen(window, !fullscreen);
  std::fprintf(stderr, "[sdl] %s\n", fullscreen ? "windowed" : "fullscreen");
}

/* ---------------------------------------------------------------- key translation */

// DirectInput key codes are PC/AT set-1 scan codes, so they follow the physical key.
int Scancode_To_DIK(SDL_Scancode sc) {
  switch (sc) {
  case SDL_SCANCODE_ESCAPE: return DIK_ESCAPE;
  case SDL_SCANCODE_1: return DIK_1;
  case SDL_SCANCODE_2: return DIK_2;
  case SDL_SCANCODE_3: return DIK_3;
  case SDL_SCANCODE_4: return DIK_4;
  case SDL_SCANCODE_5: return DIK_5;
  case SDL_SCANCODE_6: return DIK_6;
  case SDL_SCANCODE_7: return DIK_7;
  case SDL_SCANCODE_8: return DIK_8;
  case SDL_SCANCODE_9: return DIK_9;
  case SDL_SCANCODE_0: return DIK_0;
  case SDL_SCANCODE_MINUS: return DIK_MINUS;
  case SDL_SCANCODE_EQUALS: return DIK_EQUALS;
  case SDL_SCANCODE_BACKSPACE: return DIK_BACK;
  case SDL_SCANCODE_TAB: return DIK_TAB;
  case SDL_SCANCODE_Q: return DIK_Q;
  case SDL_SCANCODE_W: return DIK_W;
  case SDL_SCANCODE_E: return DIK_E;
  case SDL_SCANCODE_R: return DIK_R;
  case SDL_SCANCODE_T: return DIK_T;
  case SDL_SCANCODE_Y: return DIK_Y;
  case SDL_SCANCODE_U: return DIK_U;
  case SDL_SCANCODE_I: return DIK_I;
  case SDL_SCANCODE_O: return DIK_O;
  case SDL_SCANCODE_P: return DIK_P;
  case SDL_SCANCODE_LEFTBRACKET: return DIK_LBRACKET;
  case SDL_SCANCODE_RIGHTBRACKET: return DIK_RBRACKET;
  case SDL_SCANCODE_RETURN: return DIK_RETURN;
  case SDL_SCANCODE_LCTRL: return DIK_LCONTROL;
  case SDL_SCANCODE_A: return DIK_A;
  case SDL_SCANCODE_S: return DIK_S;
  case SDL_SCANCODE_D: return DIK_D;
  case SDL_SCANCODE_F: return DIK_F;
  case SDL_SCANCODE_G: return DIK_G;
  case SDL_SCANCODE_H: return DIK_H;
  case SDL_SCANCODE_J: return DIK_J;
  case SDL_SCANCODE_K: return DIK_K;
  case SDL_SCANCODE_L: return DIK_L;
  case SDL_SCANCODE_SEMICOLON: return DIK_SEMICOLON;
  case SDL_SCANCODE_APOSTROPHE: return DIK_APOSTROPHE;
  case SDL_SCANCODE_GRAVE: return DIK_GRAVE;
  case SDL_SCANCODE_LSHIFT: return DIK_LSHIFT;
  case SDL_SCANCODE_BACKSLASH: return DIK_BACKSLASH;
  case SDL_SCANCODE_NONUSBACKSLASH: return DIK_OEM_102;
  case SDL_SCANCODE_Z: return DIK_Z;
  case SDL_SCANCODE_X: return DIK_X;
  case SDL_SCANCODE_C: return DIK_C;
  case SDL_SCANCODE_V: return DIK_V;
  case SDL_SCANCODE_B: return DIK_B;
  case SDL_SCANCODE_N: return DIK_N;
  case SDL_SCANCODE_M: return DIK_M;
  case SDL_SCANCODE_COMMA: return DIK_COMMA;
  case SDL_SCANCODE_PERIOD: return DIK_PERIOD;
  case SDL_SCANCODE_SLASH: return DIK_SLASH;
  case SDL_SCANCODE_RSHIFT: return DIK_RSHIFT;
  case SDL_SCANCODE_KP_MULTIPLY: return DIK_MULTIPLY;
  case SDL_SCANCODE_LALT: return DIK_LMENU;
  case SDL_SCANCODE_SPACE: return DIK_SPACE;
  case SDL_SCANCODE_CAPSLOCK: return DIK_CAPITAL;
  case SDL_SCANCODE_F1: return DIK_F1;
  case SDL_SCANCODE_F2: return DIK_F2;
  case SDL_SCANCODE_F3: return DIK_F3;
  case SDL_SCANCODE_F4: return DIK_F4;
  case SDL_SCANCODE_F5: return DIK_F5;
  case SDL_SCANCODE_F6: return DIK_F6;
  case SDL_SCANCODE_F7: return DIK_F7;
  case SDL_SCANCODE_F8: return DIK_F8;
  case SDL_SCANCODE_F9: return DIK_F9;
  case SDL_SCANCODE_F10: return DIK_F10;
  case SDL_SCANCODE_F11: return DIK_F11;
  case SDL_SCANCODE_F12: return DIK_F12;
  case SDL_SCANCODE_NUMLOCKCLEAR: return DIK_NUMLOCK;
  case SDL_SCANCODE_SCROLLLOCK: return DIK_SCROLL;
  case SDL_SCANCODE_KP_7: return DIK_NUMPAD7;
  case SDL_SCANCODE_KP_8: return DIK_NUMPAD8;
  case SDL_SCANCODE_KP_9: return DIK_NUMPAD9;
  case SDL_SCANCODE_KP_MINUS: return DIK_SUBTRACT;
  case SDL_SCANCODE_KP_4: return DIK_NUMPAD4;
  case SDL_SCANCODE_KP_5: return DIK_NUMPAD5;
  case SDL_SCANCODE_KP_6: return DIK_NUMPAD6;
  case SDL_SCANCODE_KP_PLUS: return DIK_ADD;
  case SDL_SCANCODE_KP_1: return DIK_NUMPAD1;
  case SDL_SCANCODE_KP_2: return DIK_NUMPAD2;
  case SDL_SCANCODE_KP_3: return DIK_NUMPAD3;
  case SDL_SCANCODE_KP_0: return DIK_NUMPAD0;
  case SDL_SCANCODE_KP_PERIOD: return DIK_DECIMAL;
  case SDL_SCANCODE_KP_ENTER: return DIK_NUMPADENTER;
  case SDL_SCANCODE_RCTRL: return DIK_RCONTROL;
  case SDL_SCANCODE_KP_DIVIDE: return DIK_DIVIDE;
  case SDL_SCANCODE_PRINTSCREEN: return DIK_SYSRQ;
  case SDL_SCANCODE_RALT: return DIK_RMENU;
  case SDL_SCANCODE_PAUSE: return DIK_PAUSE;
  case SDL_SCANCODE_HOME: return DIK_HOME;
  case SDL_SCANCODE_UP: return DIK_UP;
  case SDL_SCANCODE_PAGEUP: return DIK_PRIOR;
  case SDL_SCANCODE_LEFT: return DIK_LEFT;
  case SDL_SCANCODE_RIGHT: return DIK_RIGHT;
  case SDL_SCANCODE_END: return DIK_END;
  case SDL_SCANCODE_DOWN: return DIK_DOWN;
  case SDL_SCANCODE_PAGEDOWN: return DIK_NEXT;
  case SDL_SCANCODE_INSERT: return DIK_INSERT;
  case SDL_SCANCODE_DELETE: return DIK_DELETE;
  case SDL_SCANCODE_LGUI: return DIK_LWIN;
  case SDL_SCANCODE_RGUI: return DIK_RWIN;
  case SDL_SCANCODE_APPLICATION: return DIK_APPS;
  default: return 0;
  }
}

// Windows virtual-key codes. Letters and digits follow the keyboard layout, like on Windows.
int Key_To_VK(SDL_Keycode key, SDL_Scancode sc) {
  if (key >= SDLK_A && key <= SDLK_Z) return 'A' + (int)(key - SDLK_A);
  if (key >= SDLK_0 && key <= SDLK_9) return '0' + (int)(key - SDLK_0);
  if (sc >= SDL_SCANCODE_F1 && sc <= SDL_SCANCODE_F12) return VK_F1 + (sc - SDL_SCANCODE_F1);
  if (sc >= SDL_SCANCODE_F13 && sc <= SDL_SCANCODE_F24) return VK_F13 + (sc - SDL_SCANCODE_F13);
  switch (sc) {
  case SDL_SCANCODE_ESCAPE: return VK_ESCAPE;
  case SDL_SCANCODE_RETURN: return VK_RETURN;
  case SDL_SCANCODE_KP_ENTER: return VK_RETURN;
  case SDL_SCANCODE_BACKSPACE: return VK_BACK;
  case SDL_SCANCODE_TAB: return VK_TAB;
  case SDL_SCANCODE_SPACE: return VK_SPACE;
  case SDL_SCANCODE_LSHIFT: return VK_LSHIFT;
  case SDL_SCANCODE_RSHIFT: return VK_RSHIFT;
  case SDL_SCANCODE_LCTRL: return VK_LCONTROL;
  case SDL_SCANCODE_RCTRL: return VK_RCONTROL;
  case SDL_SCANCODE_LALT: return VK_LMENU;
  case SDL_SCANCODE_RALT: return VK_RMENU;
  case SDL_SCANCODE_LGUI: return VK_LWIN;
  case SDL_SCANCODE_RGUI: return VK_RWIN;
  case SDL_SCANCODE_APPLICATION: return VK_APPS;
  case SDL_SCANCODE_CAPSLOCK: return VK_CAPITAL;
  case SDL_SCANCODE_NUMLOCKCLEAR: return VK_NUMLOCK;
  case SDL_SCANCODE_SCROLLLOCK: return VK_SCROLL;
  case SDL_SCANCODE_PRINTSCREEN: return VK_SNAPSHOT;
  case SDL_SCANCODE_PAUSE: return VK_PAUSE;
  case SDL_SCANCODE_INSERT: return VK_INSERT;
  case SDL_SCANCODE_DELETE: return VK_DELETE;
  case SDL_SCANCODE_HOME: return VK_HOME;
  case SDL_SCANCODE_END: return VK_END;
  case SDL_SCANCODE_PAGEUP: return VK_PRIOR;
  case SDL_SCANCODE_PAGEDOWN: return VK_NEXT;
  case SDL_SCANCODE_LEFT: return VK_LEFT;
  case SDL_SCANCODE_RIGHT: return VK_RIGHT;
  case SDL_SCANCODE_UP: return VK_UP;
  case SDL_SCANCODE_DOWN: return VK_DOWN;
  case SDL_SCANCODE_KP_0: return VK_NUMPAD0;
  case SDL_SCANCODE_KP_1: return VK_NUMPAD1;
  case SDL_SCANCODE_KP_2: return VK_NUMPAD2;
  case SDL_SCANCODE_KP_3: return VK_NUMPAD3;
  case SDL_SCANCODE_KP_4: return VK_NUMPAD4;
  case SDL_SCANCODE_KP_5: return VK_NUMPAD5;
  case SDL_SCANCODE_KP_6: return VK_NUMPAD6;
  case SDL_SCANCODE_KP_7: return VK_NUMPAD7;
  case SDL_SCANCODE_KP_8: return VK_NUMPAD8;
  case SDL_SCANCODE_KP_9: return VK_NUMPAD9;
  case SDL_SCANCODE_KP_MULTIPLY: return VK_MULTIPLY;
  case SDL_SCANCODE_KP_PLUS: return VK_ADD;
  case SDL_SCANCODE_KP_MINUS: return VK_SUBTRACT;
  case SDL_SCANCODE_KP_PERIOD: return VK_DECIMAL;
  case SDL_SCANCODE_KP_DIVIDE: return VK_DIVIDE;
  case SDL_SCANCODE_SEMICOLON: return 0xBA;    // VK_OEM_1
  case SDL_SCANCODE_EQUALS: return 0xBB;       // VK_OEM_PLUS
  case SDL_SCANCODE_COMMA: return 0xBC;        // VK_OEM_COMMA
  case SDL_SCANCODE_MINUS: return 0xBD;        // VK_OEM_MINUS
  case SDL_SCANCODE_PERIOD: return 0xBE;       // VK_OEM_PERIOD
  case SDL_SCANCODE_SLASH: return 0xBF;        // VK_OEM_2
  case SDL_SCANCODE_GRAVE: return 0xC0;        // VK_OEM_3
  case SDL_SCANCODE_LEFTBRACKET: return 0xDB;  // VK_OEM_4
  case SDL_SCANCODE_BACKSLASH: return 0xDC;    // VK_OEM_5
  case SDL_SCANCODE_RIGHTBRACKET: return 0xDD; // VK_OEM_6
  case SDL_SCANCODE_APOSTROPHE: return 0xDE;   // VK_OEM_7
  case SDL_SCANCODE_NONUSBACKSLASH: return 0xE2; // VK_OEM_102
  default: return 0;
  }
}

// The generic VK (VK_SHIFT, ...) a left/right modifier also sets, as GetAsyncKeyState reports.
int Generic_VK(int vk) {
  switch (vk) {
  case VK_LSHIFT:
  case VK_RSHIFT: return VK_SHIFT;
  case VK_LCONTROL:
  case VK_RCONTROL: return VK_CONTROL;
  case VK_LMENU:
  case VK_RMENU: return VK_MENU;
  default: return 0;
  }
}

bool Is_Extended(SDL_Scancode sc) {
  switch (sc) {
  case SDL_SCANCODE_RCTRL:
  case SDL_SCANCODE_RALT:
  case SDL_SCANCODE_INSERT:
  case SDL_SCANCODE_DELETE:
  case SDL_SCANCODE_HOME:
  case SDL_SCANCODE_END:
  case SDL_SCANCODE_PAGEUP:
  case SDL_SCANCODE_PAGEDOWN:
  case SDL_SCANCODE_LEFT:
  case SDL_SCANCODE_RIGHT:
  case SDL_SCANCODE_UP:
  case SDL_SCANCODE_DOWN:
  case SDL_SCANCODE_KP_ENTER:
  case SDL_SCANCODE_KP_DIVIDE:
  case SDL_SCANCODE_LGUI:
  case SDL_SCANCODE_RGUI:
  case SDL_SCANCODE_APPLICATION: return true;
  default: return false;
  }
}

WPARAM Mouse_Key_State() {
  SDL_MouseButtonFlags buttons = SDL_GetMouseState(nullptr, nullptr);
  SDL_Keymod mods = SDL_GetModState();
  WPARAM mk = 0;
  if (buttons & SDL_BUTTON_LMASK) mk |= MK_LBUTTON;
  if (buttons & SDL_BUTTON_RMASK) mk |= MK_RBUTTON;
  if (buttons & SDL_BUTTON_MMASK) mk |= MK_MBUTTON;
  if (mods & SDL_KMOD_SHIFT) mk |= MK_SHIFT;
  if (mods & SDL_KMOD_CTRL) mk |= MK_CONTROL;
  return mk;
}

// Keys still held when focus goes away would stay "down" forever in DirectInput.
bool g_dik_down[256];

void Release_All_Keys() {
  for (int dik = 0; dik < 256; ++dik) {
    if (g_dik_down[dik]) {
      g_dik_down[dik] = false;
      DirectInput::Port_Key_Event(dik, false);
    }
  }
}

void Handle_Key(const SDL_KeyboardEvent &k) {
  HWND hwnd = Hwnd_For(k.windowID);
  const bool down = k.down;
  // Cmd+Enter (Alt+Enter too) switches between a window and fullscreen; the game never sees it.
  if ((k.key == SDLK_RETURN || k.key == SDLK_KP_ENTER) && (k.mod & (SDL_KMOD_GUI | SDL_KMOD_ALT))) {
    if (down && !k.repeat) Toggle_Fullscreen(SDL_GetWindowFromID(k.windowID));
    return;
  }
  const int dik = Scancode_To_DIK(k.scancode);
  const int vk = Key_To_VK(k.key, k.scancode);

  if (dik && !k.repeat && g_dik_down[dik] != down) {
    g_dik_down[dik] = down;
    DirectInput::Port_Key_Event(dik, down);
  }
  if (!vk) return;
  Rebel_Set_Async_Key_State(vk, down);
  int generic = Generic_VK(vk);
  if (generic) {
    Rebel_Set_Async_Key_State(generic, down);
  }

  // WndProcs see the generic modifier code, as Windows sends it.
  int message_vk = generic ? generic : vk;
  bool alt = (SDL_GetModState() & SDL_KMOD_ALT) != 0;
  LPARAM lparam = 1 | ((LPARAM)(dik & 0xFF) << 16);
  if (Is_Extended(k.scancode)) lparam |= (LPARAM)1 << 24;
  if (alt) lparam |= (LPARAM)1 << 29;
  if (k.repeat || !down) lparam |= (LPARAM)1 << 30;
  if (!down) lparam |= (LPARAM)1 << 31;
  bool sys = alt || message_vk == VK_MENU || message_vk == VK_F10;
  UINT msg = down ? (sys ? WM_SYSKEYDOWN : WM_KEYDOWN) : (sys ? WM_SYSKEYUP : WM_KEYUP);
  Rebel_Post_Message(hwnd, msg, (WPARAM)message_vk, lparam);

  // TranslateMessage would turn these into WM_CHAR; SDL text input does not.
  if (down && !alt) {
    switch (message_vk) {
    case VK_RETURN: Rebel_Post_Message(hwnd, WM_CHAR, '\r', lparam); break;
    case VK_BACK: Rebel_Post_Message(hwnd, WM_CHAR, '\b', lparam); break;
    case VK_TAB: Rebel_Post_Message(hwnd, WM_CHAR, '\t', lparam); break;
    case VK_ESCAPE: Rebel_Post_Message(hwnd, WM_CHAR, 0x1B, lparam); break;
    default: break;
    }
  }
}

void Handle_Text(const SDL_TextInputEvent &t) {
  HWND hwnd = Hwnd_For(t.windowID);
  const char *p = t.text;
  while (p && *p) {
    Uint32 cp = SDL_StepUTF8(&p, nullptr);
    if (cp == 0) break;
    if (cp < 0x20 || cp == 0x7F) continue; // control characters come from Handle_Key
    Rebel_Post_Message(hwnd, WM_CHAR, (WPARAM)cp, 1);
  }
}

/* ---------------------------------------------------------------- window hooks */

void Activate(HWND hwnd);

void *Hook_Create(HWND hwnd, const char *title, int width, int height, DWORD style) {
  SDL_WindowFlags flags = SDL_WINDOW_HIDDEN;
  if (g_vulkan_available) flags |= SDL_WINDOW_VULKAN;
  flags |= SDL_WINDOW_RESIZABLE; // the picture scales to any window size
  if (width <= 0) width = 800;
  if (height <= 0) height = 600;
  SDL_Window *window = SDL_CreateWindow(title ? title : "Renegade", width, height, flags);
  if (!window) {
    std::fprintf(stderr, "[sdl] SDL_CreateWindow failed: %s\n", SDL_GetError());
    return nullptr;
  }
  g_windows[SDL_GetWindowID(window)] = hwnd;
  g_logical[SDL_GetWindowID(window)] = {width, height};
  Fit_Window(window, width, height);
  if (!g_focus_hwnd) g_focus_hwnd = hwnd;
  SDL_StartTextInput(window);
  if (style & WS_VISIBLE) {
    SDL_ShowWindow(window);
    Activate(hwnd);
  }
  return window;
}

void Hook_Destroy(HWND hwnd, void *pw) {
  auto *window = static_cast<SDL_Window *>(pw);
  if (!window) return;
  g_windows.erase(SDL_GetWindowID(window));
  g_logical.erase(SDL_GetWindowID(window));
  if (g_focus_hwnd == hwnd) g_focus_hwnd = g_windows.empty() ? nullptr : g_windows.begin()->second;
  SDL_DestroyWindow(window);
}

void Hook_Set_Client_Size(HWND, void *pw, int width, int height) {
  auto *window = static_cast<SDL_Window *>(pw);
  if (!window || width <= 0 || height <= 0) return;
  g_logical[SDL_GetWindowID(window)] = {width, height};
  SDL_SetWindowAspectRatio(window, (float)width / height, (float)width / height);
  if (!(SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN)) Fit_Window(window, width, height);
}

void Hook_Set_Fullscreen(HWND, void *pw, int fullscreen) {
  auto *window = static_cast<SDL_Window *>(pw);
  if (!window) return;
  const bool is_fullscreen = (SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN) != 0;
  if (is_fullscreen != (fullscreen != 0)) Toggle_Fullscreen(window);
}

// Win32 semantics: showing a top-level window activates it (WM_ACTIVATEAPP/WM_ACTIVATE), which
// is what the game waits for before it renders. macOS does not always make a process started
// from a terminal the active app, so SDL may never report focus; post the activation here.
void Activate(HWND hwnd) {
  if (!hwnd) return;
  g_focus_hwnd = hwnd;
  Apply_Mouse_Capture();
  Rebel_Post_Message(hwnd, WM_ACTIVATEAPP, TRUE, 0);
  Rebel_Post_Message(hwnd, WM_ACTIVATE, 1 /* WA_ACTIVE */, 0);
}

void Hook_Show(HWND hwnd, void *pw, int cmd) {
  auto *window = static_cast<SDL_Window *>(pw);
  if (!window) return;
  switch (cmd) {
  case SW_HIDE: SDL_HideWindow(window); break;
  case SW_MINIMIZE: SDL_MinimizeWindow(window); break;
  case SW_MAXIMIZE: SDL_MaximizeWindow(window); break;
  default:
    SDL_ShowWindow(window);
    SDL_RaiseWindow(window);
    if (cmd != SW_SHOWNOACTIVATE && cmd != SW_SHOWNA) Activate(hwnd);
    break;
  }
}

// Debugging aid: REBEL_AUTOCLICK="<frame>:<x>,<y>;<frame>:key=<SDL key name>;<frame>:text=<chars>"
// clicks at game coordinates, taps a key, or types text, once that many frames have been presented.
void Run_Autoclick() {
  struct Action {
    unsigned frame;
    int x = -1, y = -1;
    SDL_Scancode key = SDL_SCANCODE_UNKNOWN;
    std::string text;
    int stage = 0; // 0 pending, 1 pressed, 2 done
  };
  static std::vector<Action> actions;
  static bool parsed = false;
  if (!parsed) {
    parsed = true;
    const char *spec = std::getenv("REBEL_AUTOCLICK");
    std::string all = spec ? spec : "";
    size_t pos = 0;
    while (pos < all.size()) {
      size_t end = all.find(';', pos);
      std::string item = all.substr(pos, end == std::string::npos ? std::string::npos : end - pos);
      pos = end == std::string::npos ? all.size() : end + 1;
      Action a;
      size_t colon = item.find(':');
      if (colon == std::string::npos) continue;
      a.frame = (unsigned)std::atoi(item.c_str());
      std::string what = item.substr(colon + 1);
      if (what.rfind("text=", 0) == 0) {
        a.text = what.substr(5);
        if (a.text.empty()) continue;
      } else if (what.rfind("key=", 0) == 0) {
        a.key = SDL_GetScancodeFromName(what.c_str() + 4);
        if (a.key == SDL_SCANCODE_UNKNOWN) continue;
      } else if (std::sscanf(what.c_str(), "%d,%d", &a.x, &a.y) != 2) {
        continue;
      }
      actions.push_back(a);
    }
  }
  if (actions.empty() || !g_focus_hwnd) return;
  SDL_Window *window = static_cast<SDL_Window *>(Rebel_Get_Platform_Window(g_focus_hwnd));
  if (!window) return;
  const SDL_WindowID id = SDL_GetWindowID(window);
  for (Action &a : actions) {
    if (a.stage == 2 || Rebel_Presented_Frames < a.frame + (a.stage ? 3u : 0u)) continue;
    const bool down = a.stage == 0;
    SDL_Event e = {};
    if (!a.text.empty()) {
      if (down) {
        e.type = SDL_EVENT_TEXT_INPUT;
        e.text.windowID = id;
        e.text.text = a.text.c_str(); // lives as long as the static action list
        SDL_PushEvent(&e);
      }
    } else if (a.key != SDL_SCANCODE_UNKNOWN) {
      e.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
      e.key.windowID = id;
      e.key.scancode = a.key;
      e.key.key = SDL_GetKeyFromScancode(a.key, SDL_KMOD_NONE, false);
      e.key.down = down;
      SDL_PushEvent(&e);
    } else {
      LogicalSize l = Logical_For(id);
      int ww = l.w, wh = l.h;
      SDL_GetWindowSize(window, &ww, &wh);
      const float wx = (float)a.x * ww / l.w, wy = (float)a.y * wh / l.h;
      // The game moves its own cursor with relative motion; place it directly.
      if (down) DirectInput::Reset_Cursor_Pos(Vector2((float)a.x, (float)a.y));
      e.type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
      e.button.windowID = id;
      e.button.button = SDL_BUTTON_LEFT;
      e.button.down = down;
      e.button.clicks = 1;
      e.button.x = wx;
      e.button.y = wy;
      SDL_PushEvent(&e);
    }
    std::fprintf(stderr, "[autoclick] frame %u: %s\n", Rebel_Presented_Frames, down ? "press" : "release");
    ++a.stage;
  }
}

void Hook_Pump() {
  Run_Autoclick();
  SDL_Event e;
  while (SDL_PollEvent(&e)) {
    switch (e.type) {
    case SDL_EVENT_QUIT:
      if (g_focus_hwnd) Rebel_Post_Message(g_focus_hwnd, WM_CLOSE, 0, 0);
      break;
    case SDL_EVENT_WINDOW_CLOSE_REQUESTED: Rebel_Post_Message(Hwnd_For(e.window.windowID), WM_CLOSE, 0, 0); break;
    case SDL_EVENT_WINDOW_FOCUS_GAINED: Activate(Hwnd_For(e.window.windowID)); break;
    case SDL_EVENT_WINDOW_FOCUS_LOST: {
      HWND hwnd = Hwnd_For(e.window.windowID);
      Release_All_Keys();
      // The game stops rendering while inactive, like the original. REBEL_KEEP_ACTIVE=1 keeps it
      // running in the background (automated runs, screenshots).
      static const bool keep_active = SDL_getenv("REBEL_KEEP_ACTIVE") && SDL_atoi(SDL_getenv("REBEL_KEEP_ACTIVE"));
      if (keep_active) break;
      Rebel_Post_Message(hwnd, WM_ACTIVATE, 0 /* WA_INACTIVE */, 0);
      Rebel_Post_Message(hwnd, WM_ACTIVATEAPP, FALSE, 0);
      break;
    }
    case SDL_EVENT_WINDOW_RESIZED: break; // the game keeps its size; the picture is scaled
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP: Handle_Key(e.key); break;
    case SDL_EVENT_TEXT_INPUT: Handle_Text(e.text); break;
    case SDL_EVENT_MOUSE_MOTION: {
      int x, y;
      Mouse_Game_Pos(e.motion.windowID, e.motion.x, e.motion.y, x, y);
      Rebel_Set_Cursor_Client_Pos(x, y);
      Rebel_Post_Message(Hwnd_For(e.motion.windowID), WM_MOUSEMOVE, Mouse_Key_State(), MAKELPARAM(x, y));
      int dx = (int)std::lround(e.motion.xrel), dy = (int)std::lround(e.motion.yrel);
      if (dx || dy) DirectInput::Port_Mouse_Motion_Event(dx, dy);
      break;
    }
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP: {
      const bool down = e.button.down;
      int index = -1, vk = 0;
      UINT msg = 0;
      switch (e.button.button) {
      case SDL_BUTTON_LEFT:
        index = 0;
        vk = VK_LBUTTON;
        msg = down ? (e.button.clicks == 2 ? WM_LBUTTONDBLCLK : WM_LBUTTONDOWN) : WM_LBUTTONUP;
        break;
      case SDL_BUTTON_RIGHT:
        index = 1;
        vk = VK_RBUTTON;
        msg = down ? (e.button.clicks == 2 ? WM_RBUTTONDBLCLK : WM_RBUTTONDOWN) : WM_RBUTTONUP;
        break;
      case SDL_BUTTON_MIDDLE:
        index = 2;
        vk = VK_MBUTTON;
        msg = down ? (e.button.clicks == 2 ? WM_MBUTTONDBLCLK : WM_MBUTTONDOWN) : WM_MBUTTONUP;
        break;
      default: break;
      }
      if (index < 0) break;
      int x, y;
      Mouse_Game_Pos(e.button.windowID, e.button.x, e.button.y, x, y);
      Rebel_Set_Cursor_Client_Pos(x, y);
      Rebel_Set_Async_Key_State(vk, down);
      DirectInput::Port_Mouse_Button_Event(index, down);
      Rebel_Post_Message(Hwnd_For(e.button.windowID), msg, Mouse_Key_State(), MAKELPARAM(x, y));
      break;
    }
    case SDL_EVENT_MOUSE_WHEEL: {
      float notches = e.wheel.y;
      if (e.wheel.direction == SDL_MOUSEWHEEL_FLIPPED) notches = -notches;
      int delta = (int)std::lround(notches * WHEEL_DELTA);
      if (!delta) break;
      DirectInput::Port_Mouse_Wheel_Event(delta);
      int x, y;
      Mouse_Game_Pos(e.wheel.windowID, e.wheel.mouse_x, e.wheel.mouse_y, x, y);
      Rebel_Post_Message(Hwnd_For(e.wheel.windowID), WM_MOUSEWHEEL,
                         MAKEWPARAM((WORD)Mouse_Key_State(), (WORD)(short)delta), MAKELPARAM(x, y));
      break;
    }
    default: break;
    }
  }
}

void Hook_Warp_Cursor(HWND, void *pw, int x, int y) {
  auto *window = static_cast<SDL_Window *>(pw);
  if (!window) return;
  LogicalSize l = Logical_For(SDL_GetWindowID(window));
  int ww = l.w, wh = l.h;
  SDL_GetWindowSize(window, &ww, &wh);
  SDL_WarpMouseInWindow(window, (float)x * ww / l.w, (float)y * wh / l.h);
}

void Hook_Show_Cursor(int visible) {
  if (visible) {
    SDL_ShowCursor();
  } else {
    SDL_HideCursor();
  }
}

void Hook_Set_Mouse_Captured(int captured) {
  if (g_mouse_captured != (captured != 0)) std::fprintf(stderr, "[sdl] mouse %s\n", captured ? "captured" : "released");
  g_mouse_captured = captured != 0;
  Apply_Mouse_Capture();
}

void Hook_Get_Display_Size(int *width, int *height) {
  const SDL_DisplayMode *mode = SDL_GetCurrentDisplayMode(SDL_GetPrimaryDisplay());
  if (width) *width = mode ? mode->w : 1024;
  if (height) *height = mode ? mode->h : 768;
}

BOOL Hook_Set_Gamma_Ramp(const void *) { return FALSE; } // SDL3 has no gamma ramps

/* ---------------------------------------------------------------- startup */

std::string Quote_Arg(const char *arg) {
  std::string s = arg;
  if (s.find(' ') == std::string::npos) return s;
  return "\"" + s + "\"";
}

/* ---------------------------------------------------------------- game folder */

// A game folder holds the Data folder of a retail installation, as data/always.dat.
bool Is_Game_Folder(const std::string &dir) {
  return !dir.empty() && access((dir + "/data/always.dat").c_str(), R_OK) == 0;
}

// Accepts the game folder itself or its data folder.
std::string Game_Folder_From(std::string dir) {
  while (dir.size() > 1 && dir.back() == '/') dir.pop_back();
  if (Is_Game_Folder(dir)) return dir;
  size_t slash = dir.find_last_of('/');
  if (slash != std::string::npos) {
    std::string leaf = dir.substr(slash + 1), parent = dir.substr(0, slash);
    for (char &c : leaf) c = (char)std::tolower((unsigned char)c);
    if (leaf == "data" && Is_Game_Folder(parent)) return parent;
  }
  return std::string();
}

std::string Saved_Game_Folder_File() {
  const char *home = std::getenv("HOME");
  return home ? std::string(home) + "/Library/Application Support/CnC_Rebel/gamedir.txt" : std::string();
}

std::string Load_Saved_Game_Folder() {
  std::ifstream in(Saved_Game_Folder_File());
  std::string dir;
  std::getline(in, dir);
  return dir;
}

void Save_Game_Folder(const std::string &dir) {
  std::string file = Saved_Game_Folder_File();
  if (file.empty()) return;
  mkdir(file.substr(0, file.find_last_of('/')).c_str(), 0755);
  std::ofstream(file) << dir << "\n";
}

struct FolderDialogState {
  bool done = false;
  std::string choice;
};

void SDLCALL On_Folder_Chosen(void *userdata, const char *const *files, int) {
  auto *state = static_cast<FolderDialogState *>(userdata);
  if (files && files[0]) state->choice = files[0];
  state->done = true;
}

// Asks for the game folder until the player picks a valid one or cancels.
std::string Ask_For_Game_Folder() {
  SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_INFORMATION, "Renegade",
                           "Choose the folder that contains the \"data\" folder copied from your own "
                           "installation of Command & Conquer: Renegade (the folder with always.dat).",
                           nullptr);
  const char *home = std::getenv("HOME");
  for (;;) {
    FolderDialogState state;
    SDL_ShowOpenFolderDialog(On_Folder_Chosen, &state, nullptr, home, false);
    while (!state.done) {
      SDL_Event e;
      if (SDL_WaitEventTimeout(&e, 100) && e.type == SDL_EVENT_QUIT) return std::string();
    }
    if (state.choice.empty()) return std::string();
    std::string dir = Game_Folder_From(state.choice);
    if (!dir.empty()) return dir;
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_WARNING, "Renegade",
                             "That folder does not contain data/always.dat. Choose the folder that "
                             "contains the game's \"data\" folder, or the \"data\" folder itself.",
                             nullptr);
  }
}

// No folder given: the one used last time, ~/Games/Renegade, the folder that holds the app, or ask.
std::string Find_Game_Folder() {
  std::vector<std::string> candidates = {Load_Saved_Game_Folder()};
  if (const char *home = std::getenv("HOME")) candidates.push_back(std::string(home) + "/Games/Renegade");
  if (const char *base = SDL_GetBasePath()) {
    std::string dir = base; // .../Renegade.app/Contents/Resources/ inside a bundle
    size_t app = dir.find(".app/Contents/");
    if (app != std::string::npos) dir = dir.substr(0, dir.find_last_of('/', app));
    candidates.push_back(dir);
  }
  for (const std::string &c : candidates) {
    std::string dir = Game_Folder_From(c);
    if (!dir.empty()) return dir;
  }
  return Ask_For_Game_Folder();
}

} // namespace

int main(int argc, char **argv) {
  const char *game_dir = std::getenv("REBEL_GAME_DIR");
  std::string command_line;
  for (int i = 1; i < argc; ++i) {
    if (std::strcmp(argv[i], "--game-dir") == 0 && i + 1 < argc) {
      game_dir = argv[++i];
      continue;
    }
    if (!command_line.empty()) command_line += ' ';
    command_line += Quote_Arg(argv[i]);
  }
  if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS)) {
    std::fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError());
    return 1;
  }
  std::string found_dir;
  if (!game_dir) {
    found_dir = Find_Game_Folder();
    if (found_dir.empty()) {
      SDL_Quit();
      return 1;
    }
    Save_Game_Folder(found_dir);
    game_dir = found_dir.c_str();
  }
  if (chdir(game_dir) != 0) {
    std::fprintf(stderr, "Cannot enter game folder %s\n", game_dir);
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Renegade", "Cannot open the game folder.", nullptr);
    SDL_Quit();
    return 1;
  }
  // dlopen() does not look in Homebrew's prefix; try the known MoltenVK locations, then
  // SDL's default search (Vulkan loader or MoltenVK on the standard paths).
  // Inside the app bundle, MoltenVK sits in Contents/Frameworks.
  std::string bundled_vulkan;
  if (const char *base = SDL_GetBasePath()) bundled_vulkan = std::string(base) + "../Frameworks/libMoltenVK.dylib";
  const char *vulkan_candidates[] = {std::getenv("REBEL_VULKAN_LIBRARY"),
                                     bundled_vulkan.empty() ? nullptr : bundled_vulkan.c_str(), "libMoltenVK.dylib",
                                     "/opt/homebrew/lib/libMoltenVK.dylib", "/usr/local/lib/libMoltenVK.dylib",
                                     nullptr};
  for (const char *candidate : vulkan_candidates) {
    if (candidate && SDL_Vulkan_LoadLibrary(candidate)) {
      g_vulkan_available = true;
      break;
    }
  }
  if (!g_vulkan_available) g_vulkan_available = SDL_Vulkan_LoadLibrary(nullptr);
  if (!g_vulkan_available) {
    std::fprintf(stderr, "[sdl] No Vulkan loader (%s): windows open without a 3D surface\n", SDL_GetError());
  }

  static const RebelWindowHooks hooks = {Hook_Create,       Hook_Destroy,     Hook_Set_Client_Size,
                                         Hook_Show,         Hook_Pump,        Hook_Warp_Cursor,
                                         Hook_Show_Cursor,  Hook_Get_Display_Size, Hook_Set_Gamma_Ramp,
                                         Hook_Set_Fullscreen, Hook_Set_Mouse_Captured};
  Rebel_Set_Window_Hooks(&hooks);

  std::vector<char> cmd(command_line.begin(), command_line.end());
  cmd.push_back(0);
  int result = WinMain(nullptr, nullptr, cmd.data(), SW_SHOWNORMAL);

  if (g_vulkan_available) SDL_Vulkan_UnloadLibrary();
  SDL_Quit();
  return result;
}
