/*
** Command & Conquer Renegade(tm) - non-Windows port.
** Licensed under the GNU GPL v3, same as the rest of the code base.
**
** Connection between the Win32 window/message shim (win32shim_user.cpp) and the real
** platform layer (SDL). The game keeps creating "Win32" windows and receiving WM_* messages
** in its WndProc; the platform layer creates the real window through these hooks and feeds
** input back as messages.
*/
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

typedef struct RebelWindowHooks {
  /* A game window was created: make the real one. Returns the platform window. */
  void *(*create)(HWND hwnd, const char *title, int client_width, int client_height, DWORD style);
  void (*destroy)(HWND hwnd, void *platform_window);
  void (*set_client_size)(HWND hwnd, void *platform_window, int width, int height);
  void (*show)(HWND hwnd, void *platform_window, int show_command);
  /* Pull pending OS events and turn them into messages (Rebel_Post_Message). */
  void (*pump)(void);
  void (*warp_cursor)(HWND hwnd, void *platform_window, int client_x, int client_y);
  void (*show_cursor)(int visible);
  void (*get_display_size)(int *width, int *height);
  BOOL (*set_gamma_ramp)(const void *ramp_3x256_words);
  /* Cover the whole display (desktop fullscreen) or go back to a window. The client size the
     game sees does not change: the platform scales the picture and the mouse. */
  void (*set_fullscreen)(HWND hwnd, void *platform_window, int fullscreen);
  /* The game reads the mouse itself (DirectInput, exclusive): while captured, hide the system
     cursor and report unbounded relative motion. The game draws and clamps its own cursor. */
  void (*set_mouse_captured)(int captured);
} RebelWindowHooks;

void Rebel_Set_Window_Hooks(const RebelWindowHooks *hooks);
void *Rebel_Get_Platform_Window(HWND hwnd);
void Rebel_Set_Window_Fullscreen(HWND hwnd, BOOL fullscreen);
void Rebel_Set_Mouse_Captured(BOOL captured);
/* Frames presented so far (the renderer counts them; debugging aids use them as a clock). */
extern unsigned Rebel_Presented_Frames;

/* Called by the platform layer. */
void Rebel_Post_Message(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam);
void Rebel_Window_Client_Resized(HWND hwnd, int width, int height);
void Rebel_Set_Cursor_Client_Pos(int x, int y);
void Rebel_Set_Async_Key_State(int virtual_key, BOOL down);

#ifdef __cplusplus
}
#endif
