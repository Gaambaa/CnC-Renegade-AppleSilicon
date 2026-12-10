/*
** Command & Conquer Renegade(tm) - non-Windows port.
** Licensed under the GNU GPL v3, same as the rest of the code base.
**
** Win32 windows, message queue and input state. The game's windows are plain records here;
** the real window comes from the platform layer through RebelWindowHooks (rebel_window.h).
** Messages posted by the platform layer reach the game's WndProc through the usual
** PeekMessage/DispatchMessage loop.
*/
#include <windows.h>

#include <atomic>
#include <cstdio>
#include <cstring>
#include <deque>
#include <map>
#include <mutex>
#include <spawn.h>
#include <string>

extern char **environ;

namespace {

constexpr uint32_t kWindowMagic = 0x57494e44; // 'WIND'

struct ShimWindow {
  uint32_t magic = kWindowMagic;
  WNDPROC proc = nullptr;
  DWORD style = 0;
  DWORD ex_style = 0;
  LONG user_data = 0;
  int x = 0, y = 0;
  int client_width = 640, client_height = 480;
  bool visible = false;
  std::string title;
  void *platform = nullptr;
};

RebelWindowHooks g_hooks = {};
std::mutex g_lock;
std::map<std::string, WNDPROC> g_classes; // class name (lower case) -> WndProc
std::deque<MSG> g_queue;
HWND g_focus = nullptr;
HWND g_main = nullptr;
POINT g_cursor = {0, 0};
SHORT g_keys[256] = {};
int g_cursor_count = 0;
bool g_quit_posted = false;
int g_quit_code = 0;

ShimWindow *as_window(HWND hwnd) {
  auto *w = static_cast<ShimWindow *>(hwnd);
  return (w && w->magic == kWindowMagic) ? w : nullptr;
}

std::string lower(const char *s) {
  std::string r = s ? s : "";
  for (char &c : r) c = (char)tolower((unsigned char)c);
  return r;
}

void pump() {
  if (g_hooks.pump) g_hooks.pump();
}

bool pop_message(LPMSG msg, HWND hwnd, UINT fmin, UINT fmax, bool remove) {
  std::lock_guard<std::mutex> guard(g_lock);
  for (auto it = g_queue.begin(); it != g_queue.end(); ++it) {
    if (hwnd && it->hwnd != hwnd) continue;
    if ((fmin || fmax) && (it->message < fmin || it->message > fmax)) continue;
    *msg = *it;
    if (remove) g_queue.erase(it);
    return true;
  }
  if (g_quit_posted && !hwnd) {
    memset(msg, 0, sizeof(*msg));
    msg->message = WM_QUIT;
    msg->wParam = (WPARAM)g_quit_code;
    if (remove) g_quit_posted = false;
    return true;
  }
  return false;
}

} // namespace

extern "C" {

/* ---------------------------------------------------------------- platform hooks */
void Rebel_Set_Window_Hooks(const RebelWindowHooks *hooks) { g_hooks = hooks ? *hooks : RebelWindowHooks{}; }

void *Rebel_Get_Platform_Window(HWND hwnd) {
  ShimWindow *w = as_window(hwnd);
  return w ? w->platform : nullptr;
}

unsigned Rebel_Presented_Frames = 0;

void Rebel_Set_Window_Fullscreen(HWND hwnd, BOOL fullscreen) {
  ShimWindow *w = as_window(hwnd);
  if (w && g_hooks.set_fullscreen) g_hooks.set_fullscreen(hwnd, w->platform, fullscreen);
}

void Rebel_Set_Mouse_Captured(BOOL captured) {
  if (g_hooks.set_mouse_captured) g_hooks.set_mouse_captured(captured ? 1 : 0);
}

void Rebel_Post_Message(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
  PostMessageA(hwnd ? hwnd : g_main, msg, wparam, lparam);
}

void Rebel_Window_Client_Resized(HWND hwnd, int width, int height) {
  if (ShimWindow *w = as_window(hwnd)) {
    w->client_width = width;
    w->client_height = height;
  }
}

void Rebel_Set_Cursor_Client_Pos(int x, int y) {
  g_cursor.x = x;
  g_cursor.y = y;
}

void Rebel_Set_Async_Key_State(int vk, BOOL down) {
  if (vk < 0 || vk > 255) return;
  // Bit 15: currently down. Bit 0: pressed since the last query (GetAsyncKeyState).
  g_keys[vk] = down ? (SHORT)0x8001 : 0;
}

/* ---------------------------------------------------------------- classes and windows */
ATOM RegisterClassA(const WNDCLASSA *wc) {
  if (!wc || !wc->lpszClassName) return 0;
  std::lock_guard<std::mutex> guard(g_lock);
  g_classes[lower(wc->lpszClassName)] = wc->lpfnWndProc;
  return (ATOM)g_classes.size();
}

ATOM RegisterClassExA(const WNDCLASSEXA *wc) {
  if (!wc || !wc->lpszClassName) return 0;
  std::lock_guard<std::mutex> guard(g_lock);
  g_classes[lower(wc->lpszClassName)] = wc->lpfnWndProc;
  return (ATOM)g_classes.size();
}

BOOL UnregisterClassA(LPCSTR name, HINSTANCE) {
  std::lock_guard<std::mutex> guard(g_lock);
  return g_classes.erase(lower(name)) ? TRUE : FALSE;
}

HWND CreateWindowExA(DWORD ex_style, LPCSTR class_name, LPCSTR title, DWORD style, int x, int y, int width, int height,
                     HWND parent, HMENU menu, HINSTANCE instance, LPVOID param) {
  WNDPROC proc = nullptr;
  {
    std::lock_guard<std::mutex> guard(g_lock);
    auto it = g_classes.find(lower(class_name));
    if (it == g_classes.end()) {
      fprintf(stderr, "[win32shim] CreateWindowEx: class '%s' is not registered\n", class_name ? class_name : "");
      SetLastError(1407); // ERROR_CANNOT_FIND_WND_CLASS
      return nullptr;
    }
    proc = it->second;
  }
  auto *w = new ShimWindow;
  w->proc = proc;
  w->style = style;
  w->ex_style = ex_style;
  w->title = title ? title : "";
  w->x = (x == CW_USEDEFAULT) ? 0 : x;
  w->y = (y == CW_USEDEFAULT) ? 0 : y;
  if (width > 0 && width != CW_USEDEFAULT) w->client_width = width;
  if (height > 0 && height != CW_USEDEFAULT) w->client_height = height;
  HWND hwnd = (HWND)w;
  if (!parent && !g_main) g_main = hwnd;
  if (g_hooks.create) w->platform = g_hooks.create(hwnd, w->title.c_str(), w->client_width, w->client_height, style);
  w->visible = (style & WS_VISIBLE) != 0;

  CREATESTRUCTA cs = {};
  cs.lpCreateParams = param;
  cs.hInstance = instance;
  cs.hMenu = menu;
  cs.hwndParent = parent;
  cs.cx = w->client_width;
  cs.cy = w->client_height;
  cs.x = w->x;
  cs.y = w->y;
  cs.style = (LONG)style;
  cs.lpszName = title;
  cs.lpszClass = class_name;
  cs.dwExStyle = ex_style;
  if (proc && proc(hwnd, WM_CREATE, 0, (LPARAM)&cs) == -1) {
    DestroyWindow(hwnd);
    return nullptr;
  }
  return hwnd;
}

BOOL DestroyWindow(HWND hwnd) {
  ShimWindow *w = as_window(hwnd);
  if (!w) return FALSE;
  if (w->proc) w->proc(hwnd, WM_DESTROY, 0, 0);
  if (g_hooks.destroy) g_hooks.destroy(hwnd, w->platform);
  {
    std::lock_guard<std::mutex> guard(g_lock);
    for (auto it = g_queue.begin(); it != g_queue.end();) it = (it->hwnd == hwnd) ? g_queue.erase(it) : it + 1;
  }
  if (g_main == hwnd) g_main = nullptr;
  if (g_focus == hwnd) g_focus = nullptr;
  w->magic = 0;
  delete w;
  return TRUE;
}

BOOL IsWindow(HWND hwnd) { return as_window(hwnd) != nullptr; }

BOOL ShowWindow(HWND hwnd, int cmd) {
  ShimWindow *w = as_window(hwnd);
  if (!w) return FALSE;
  BOOL was_visible = w->visible;
  w->visible = cmd != SW_HIDE && cmd != SW_MINIMIZE;
  if (g_hooks.show) g_hooks.show(hwnd, w->platform, cmd);
  return was_visible;
}

BOOL UpdateWindow(HWND hwnd) { return as_window(hwnd) != nullptr; }
BOOL InvalidateRect(HWND, const RECT *, BOOL) { return TRUE; }

BOOL SetForegroundWindow(HWND hwnd) {
  g_focus = hwnd;
  return TRUE;
}
HWND GetForegroundWindow(void) { return g_focus ? g_focus : g_main; }
HWND SetFocus(HWND hwnd) {
  HWND old = g_focus;
  g_focus = hwnd;
  return old;
}
HWND GetFocus(void) { return g_focus; }
HWND GetActiveWindow(void) { return g_focus ? g_focus : g_main; }
HWND GetDesktopWindow(void) { return nullptr; }
BOOL IsIconic(HWND) { return FALSE; }
HMENU GetMenu(HWND) { return nullptr; }

LONG GetWindowLongA(HWND hwnd, int index) {
  ShimWindow *w = as_window(hwnd);
  if (!w) return 0;
  switch (index) {
  case GWL_STYLE:
    return (LONG)w->style;
  case GWL_EXSTYLE:
    return (LONG)w->ex_style;
  case GWL_USERDATA:
    return w->user_data;
  default:
    return 0;
  }
}

LONG SetWindowLongA(HWND hwnd, int index, LONG value) {
  ShimWindow *w = as_window(hwnd);
  if (!w) return 0;
  LONG old = GetWindowLongA(hwnd, index);
  switch (index) {
  case GWL_STYLE:
    w->style = (DWORD)value;
    break;
  case GWL_EXSTYLE:
    w->ex_style = (DWORD)value;
    break;
  case GWL_USERDATA:
    w->user_data = value;
    break;
  default:
    break;
  }
  return old;
}

BOOL SetWindowTextA(HWND hwnd, LPCSTR text) {
  ShimWindow *w = as_window(hwnd);
  if (!w) return FALSE;
  w->title = text ? text : "";
  return TRUE;
}

BOOL SetWindowPos(HWND hwnd, HWND, int x, int y, int cx, int cy, UINT flags) {
  ShimWindow *w = as_window(hwnd);
  if (!w) return FALSE;
  if (!(flags & SWP_NOMOVE)) {
    w->x = x;
    w->y = y;
  }
  if (!(flags & SWP_NOSIZE) && cx > 0 && cy > 0 && (cx != w->client_width || cy != w->client_height)) {
    w->client_width = cx;
    w->client_height = cy;
    if (g_hooks.set_client_size) g_hooks.set_client_size(hwnd, w->platform, cx, cy);
  }
  if (flags & SWP_SHOWWINDOW) ShowWindow(hwnd, SW_SHOW);
  return TRUE;
}

BOOL MoveWindow(HWND hwnd, int x, int y, int width, int height, BOOL) {
  return SetWindowPos(hwnd, nullptr, x, y, width, height, SWP_NOZORDER);
}

BOOL GetClientRect(HWND hwnd, LPRECT rect) {
  ShimWindow *w = as_window(hwnd);
  if (!w || !rect) return FALSE;
  rect->left = rect->top = 0;
  rect->right = w->client_width;
  rect->bottom = w->client_height;
  return TRUE;
}

BOOL GetWindowRect(HWND hwnd, LPRECT rect) {
  ShimWindow *w = as_window(hwnd);
  if (!w || !rect) return FALSE;
  rect->left = w->x;
  rect->top = w->y;
  rect->right = w->x + w->client_width;
  rect->bottom = w->y + w->client_height;
  return TRUE;
}

// The platform window is sized by its client area, so there is no frame to add.
BOOL AdjustWindowRect(LPRECT rect, DWORD, BOOL) { return rect != nullptr; }
BOOL AdjustWindowRectEx(LPRECT rect, DWORD, BOOL, DWORD) { return rect != nullptr; }

int GetSystemMetrics(int index) {
  int w = 1920, h = 1080;
  if (g_hooks.get_display_size) g_hooks.get_display_size(&w, &h);
  switch (index) {
  case SM_CXSCREEN:
    return w;
  case SM_CYSCREEN:
    return h;
  default:
    return 0;
  }
}

/* ---------------------------------------------------------------- messages */
BOOL PostMessageA(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
  MSG m = {};
  m.hwnd = hwnd;
  m.message = msg;
  m.wParam = wparam;
  m.lParam = lparam;
  m.time = GetTickCount();
  m.pt = g_cursor;
  std::lock_guard<std::mutex> guard(g_lock);
  g_queue.push_back(m);
  return TRUE;
}

LRESULT SendMessageA(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
  ShimWindow *w = as_window(hwnd);
  return (w && w->proc) ? w->proc(hwnd, msg, wparam, lparam) : 0;
}

void PostQuitMessage(int exit_code) {
  std::lock_guard<std::mutex> guard(g_lock);
  g_quit_posted = true;
  g_quit_code = exit_code;
}

BOOL PeekMessageA(LPMSG msg, HWND hwnd, UINT fmin, UINT fmax, UINT remove) {
  if (!msg) return FALSE;
  if (pop_message(msg, hwnd, fmin, fmax, (remove & PM_REMOVE) != 0)) return TRUE;
  pump();
  return pop_message(msg, hwnd, fmin, fmax, (remove & PM_REMOVE) != 0) ? TRUE : FALSE;
}

BOOL GetMessageA(LPMSG msg, HWND hwnd, UINT fmin, UINT fmax) {
  if (!msg) return -1;
  while (!pop_message(msg, hwnd, fmin, fmax, true)) {
    pump();
    if (pop_message(msg, hwnd, fmin, fmax, true)) break;
    Sleep(1);
  }
  return msg->message == WM_QUIT ? FALSE : TRUE;
}

BOOL WaitMessage(void) {
  pump();
  return TRUE;
}

// The platform layer already produces WM_CHAR, so there is nothing to translate.
BOOL TranslateMessage(const MSG *) { return FALSE; }

LRESULT DispatchMessageA(const MSG *msg) {
  if (!msg) return 0;
  ShimWindow *w = as_window(msg->hwnd);
  return (w && w->proc) ? w->proc(msg->hwnd, msg->message, msg->wParam, msg->lParam) : 0;
}

LRESULT DefWindowProcA(HWND hwnd, UINT msg, WPARAM, LPARAM) {
  if (msg == WM_CLOSE) DestroyWindow(hwnd);
  return 0;
}

/* ---------------------------------------------------------------- input state */
SHORT GetAsyncKeyState(int vk) {
  if (vk < 0 || vk > 255) return 0;
  SHORT state = g_keys[vk];
  g_keys[vk] &= (SHORT)0x8000; // clear "pressed since last call"
  return state;
}

BOOL GetKeyboardState(PBYTE state) {
  if (!state) return FALSE;
  for (int i = 0; i < 256; ++i) state[i] = (g_keys[i] & 0x8000) ? 0x80 : 0;
  return TRUE;
}

SHORT GetKeyState(int vk) {
  if (vk < 0 || vk > 255) return 0;
  return (SHORT)(g_keys[vk] & 0x8000);
}

BOOL GetCursorPos(LPPOINT pt) {
  if (!pt) return FALSE;
  *pt = g_cursor; // window at (0,0): screen and client coordinates are the same
  return TRUE;
}

BOOL SetCursorPos(int x, int y) {
  g_cursor.x = x;
  g_cursor.y = y;
  if (g_hooks.warp_cursor && g_main) g_hooks.warp_cursor(g_main, Rebel_Get_Platform_Window(g_main), x, y);
  return TRUE;
}

BOOL ScreenToClient(HWND, LPPOINT pt) { return pt != nullptr; }
BOOL ClientToScreen(HWND, LPPOINT pt) { return pt != nullptr; }

int ShowCursor(BOOL show) {
  g_cursor_count += show ? 1 : -1;
  if (g_hooks.show_cursor) g_hooks.show_cursor(g_cursor_count >= 0);
  return g_cursor_count;
}

HCURSOR SetCursor(HCURSOR cursor) { return cursor; }
HCURSOR LoadCursorA(HINSTANCE, LPCSTR) { return (HCURSOR)(uintptr_t)1; }
HICON LoadIconA(HINSTANCE, LPCSTR) { return (HICON)(uintptr_t)1; }
BOOL ClipCursor(const RECT *) { return TRUE; }
HWND SetCapture(HWND hwnd) { return hwnd; }
BOOL ReleaseCapture(void) { return TRUE; }

BOOL SystemParametersInfoA(UINT action, UINT, PVOID pv, UINT) {
  if (action == SPI_GETWHEELSCROLLLINES && pv) {
    *(UINT *)pv = 3;
    return TRUE;
  }
  return FALSE;
}

/* ---------------------------------------------------------------- locale and text */
UINT GetACP(void) { return 1252; }

int MulDiv(int number, int numerator, int denominator) {
  if (denominator == 0) return -1;
  long long v = (long long)number * numerator;
  // Round half away from zero, like Windows.
  long long half = (denominator > 0 ? denominator : -denominator) / 2;
  v += ((v < 0) != (denominator < 0)) ? -half : half;
  return (int)(v / denominator);
}

int CompareStringW(LCID, DWORD flags, LPCWSTR a, int a_len, LPCWSTR b, int b_len) {
  std::wstring sa = a ? (a_len < 0 ? std::wstring(a) : std::wstring(a, (size_t)a_len)) : std::wstring();
  std::wstring sb = b ? (b_len < 0 ? std::wstring(b) : std::wstring(b, (size_t)b_len)) : std::wstring();
  int r = (flags & NORM_IGNORECASE) ? wcscasecmp(sa.c_str(), sb.c_str()) : wcscmp(sa.c_str(), sb.c_str());
  return r < 0 ? CSTR_LESS_THAN : (r > 0 ? CSTR_GREATER_THAN : CSTR_EQUAL);
}

LPWSTR lstrcpynW(LPWSTR dst, LPCWSTR src, int max) {
  if (!dst || max <= 0) return dst;
  int i = 0;
  for (; src && i < max - 1 && src[i]; ++i) dst[i] = src[i];
  dst[i] = 0;
  return dst;
}

int lstrlenW(LPCWSTR s) { return s ? (int)wcslen(s) : 0; }

/* ---------------------------------------------------------------- gamma */
BOOL Rebel_Set_Gamma_Ramp_Internal(const void *ramp) {
  return (g_hooks.set_gamma_ramp && ramp) ? g_hooks.set_gamma_ramp(ramp) : FALSE;
}

/* ---------------------------------------------------------------- misc */
HINSTANCE ShellExecuteA(HWND, LPCSTR, LPCSTR file, LPCSTR, LPCSTR, INT) {
  // Used to open web pages and documents: hand them to the OS.
  if (!file || !*file) return (HINSTANCE)(uintptr_t)2;
#ifdef __APPLE__
  pid_t pid;
  const char *argv[] = {"/usr/bin/open", file, nullptr};
  if (posix_spawn(&pid, argv[0], nullptr, nullptr, (char *const *)argv, environ) == 0) return (HINSTANCE)(uintptr_t)33;
#endif
  return (HINSTANCE)(uintptr_t)2;
}

} // extern "C"
