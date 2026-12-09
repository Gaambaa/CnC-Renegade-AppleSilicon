/*
** Command & Conquer Renegade(tm) - non-Windows port.
** Licensed under the GNU GPL v3, same as the rest of the code base.
**
** The rest of the Win32 surface the game shell and Westwood Online touch. Almost all of it
** answers "not present": there is no Win32 registry (game settings live in RegistryClass,
** registry_posix.cpp), no other Win32 processes to find, no CD drive, no version resources.
** Consoles write to stdout.
*/
#include <windows.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <string>
#include <vector>

#include <sys/param.h>
#include <sys/mount.h>
#include <sys/sysctl.h>
#include <unistd.h>
#ifdef __APPLE__
#include <mach/mach.h>
#endif

extern "C" {

/* ---------------------------------------------------------------- registry */
LONG RegOpenKeyExA(HKEY, LPCSTR, DWORD, REGSAM, PHKEY result) {
  if (result) *result = nullptr;
  return ERROR_FILE_NOT_FOUND;
}
LONG RegCreateKeyExA(HKEY, LPCSTR, DWORD, LPSTR, DWORD, REGSAM, LPSECURITY_ATTRIBUTES, PHKEY result, LPDWORD) {
  if (result) *result = nullptr;
  return ERROR_ACCESS_DENIED;
}
LONG RegCloseKey(HKEY) { return ERROR_SUCCESS; }
LONG RegQueryValueExA(HKEY, LPCSTR, LPDWORD, LPDWORD, LPBYTE, LPDWORD) { return ERROR_FILE_NOT_FOUND; }
LONG RegSetValueExA(HKEY, LPCSTR, DWORD, DWORD, const BYTE *, DWORD) { return ERROR_ACCESS_DENIED; }
LONG RegEnumValueA(HKEY, DWORD, LPSTR, LPDWORD, LPDWORD, LPDWORD, LPBYTE, LPDWORD) { return ERROR_NO_MORE_ITEMS; }
LONG RegEnumKeyExA(HKEY, DWORD, LPSTR, LPDWORD, LPDWORD, LPSTR, LPDWORD, LPFILETIME) { return ERROR_NO_MORE_ITEMS; }
LONG RegDeleteValueA(HKEY, LPCSTR) { return ERROR_FILE_NOT_FOUND; }
LONG RegDeleteKeyA(HKEY, LPCSTR) { return ERROR_FILE_NOT_FOUND; }

/* ---------------------------------------------------------------- processes */
BOOL CreateProcessA(LPCSTR app, LPSTR cmd, LPSECURITY_ATTRIBUTES, LPSECURITY_ATTRIBUTES, BOOL, DWORD, LPVOID, LPCSTR,
                    LPSTARTUPINFOA, LPPROCESS_INFORMATION pi) {
  // Only used to launch Windows helpers (patcher, browser, slave servers).
  std::fprintf(stderr, "CreateProcess: not supported (%s %s)\n", app ? app : "", cmd ? cmd : "");
  if (pi) std::memset(pi, 0, sizeof(*pi));
  SetLastError(ERROR_FILE_NOT_FOUND);
  return FALSE;
}
HANDLE OpenProcess(DWORD, BOOL, DWORD) { return nullptr; }
BOOL TerminateProcess(HANDLE, UINT) { return FALSE; }
BOOL GetExitCodeProcess(HANDLE, LPDWORD code) {
  if (code) *code = 0;
  return FALSE;
}
DWORD GetProcessVersion(DWORD) { return 0x00050001; /* what Windows XP reports */ }
BOOL GetProcessTimes(HANDLE, LPFILETIME creation, LPFILETIME exit_time, LPFILETIME kernel, LPFILETIME user) {
  // 100 ns units, as FILETIME expects.
  clock_t ticks = clock();
  unsigned long long user_100ns = (unsigned long long)ticks * 10000000ull / CLOCKS_PER_SEC;
  FILETIME zero = {0, 0};
  if (creation) *creation = zero;
  if (exit_time) *exit_time = zero;
  if (kernel) *kernel = zero;
  if (user) {
    user->dwLowDateTime = (DWORD)user_100ns;
    user->dwHighDateTime = (DWORD)(user_100ns >> 32);
  }
  return TRUE;
}
void ExitProcess(UINT code) { std::exit((int)code); }
void ExitThread(DWORD code) {
  (void)code;
  pthread_exit(nullptr);
}
HANDLE OpenMutexA(DWORD, BOOL, LPCSTR) {
  // Named mutexes are only used to detect another running copy; there never is one.
  SetLastError(ERROR_FILE_NOT_FOUND);
  return nullptr;
}

/* ---------------------------------------------------------------- system information */
BOOL GetComputerNameA(LPSTR name, LPDWORD size) {
  if (!name || !size) return FALSE;
  char host[256] = {0};
  if (gethostname(host, sizeof(host) - 1) != 0) std::strcpy(host, "localhost");
  char *dot = std::strchr(host, '.');
  if (dot) *dot = 0;
  size_t len = std::strlen(host);
  if (len > MAX_COMPUTERNAME_LENGTH) len = MAX_COMPUTERNAME_LENGTH;
  if (*size < len + 1) {
    *size = (DWORD)(len + 1);
    SetLastError(ERROR_BUFFER_OVERFLOW);
    return FALSE;
  }
  std::memcpy(name, host, len);
  name[len] = 0;
  *size = (DWORD)len;
  return TRUE;
}

void GlobalMemoryStatus(LPMEMORYSTATUS status) {
  if (!status) return;
  unsigned long long total = 0;
  size_t len = sizeof(total);
#ifdef __APPLE__
  sysctlbyname("hw.memsize", &total, &len, nullptr, 0);
#endif
  unsigned long long avail = total / 2;
#ifdef __APPLE__
  vm_statistics64_data_t vm;
  mach_msg_type_number_t count = HOST_VM_INFO64_COUNT;
  if (host_statistics64(mach_host_self(), HOST_VM_INFO64, (host_info64_t)&vm, &count) == KERN_SUCCESS) {
    avail = (unsigned long long)(vm.free_count + vm.inactive_count) * (unsigned long long)vm_page_size;
  }
#endif
  // The game was written for a 32-bit address space; clamp so its arithmetic stays sane.
  const unsigned long long cap = 0x7FFFFFFFull;
  status->dwLength = sizeof(*status);
  status->dwMemoryLoad = total ? (DWORD)(100 - (avail * 100 / total)) : 0;
  status->dwTotalPhys = (SIZE_T)(total > cap ? cap : total);
  status->dwAvailPhys = (SIZE_T)(avail > cap ? cap : avail);
  status->dwTotalPageFile = status->dwTotalPhys;
  status->dwAvailPageFile = status->dwAvailPhys;
  status->dwTotalVirtual = (SIZE_T)cap;
  status->dwAvailVirtual = (SIZE_T)cap;
}

static UINT Copy_Out(LPSTR buffer, UINT size, const char *value) {
  UINT len = (UINT)std::strlen(value);
  if (!buffer || size <= len) return len + 1;
  std::memcpy(buffer, value, len + 1);
  return len;
}
UINT GetSystemDirectoryA(LPSTR buffer, UINT size) { return Copy_Out(buffer, size, "/usr/lib"); }
UINT GetWindowsDirectoryA(LPSTR buffer, UINT size) { return Copy_Out(buffer, size, "/"); }

DWORD SearchPathA(LPCSTR path, LPCSTR file, LPCSTR ext, DWORD size, LPSTR buffer, LPSTR *file_part) {
  if (!file) return 0;
  std::string name = file;
  if (ext && name.find('.') == std::string::npos) name += ext;
  std::string candidates[2] = {path ? std::string(path) + "/" + name : name, name};
  for (const std::string &c : candidates) {
    if (access(c.c_str(), F_OK) == 0) {
      if (!buffer || size <= c.size()) return (DWORD)c.size() + 1;
      std::memcpy(buffer, c.c_str(), c.size() + 1);
      if (file_part) {
        char *slash = std::strrchr(buffer, '/');
        *file_part = slash ? slash + 1 : buffer;
      }
      return (DWORD)c.size();
    }
  }
  SetLastError(ERROR_FILE_NOT_FOUND);
  return 0;
}

/* ---------------------------------------------------------------- drives */
DWORD GetLogicalDriveStringsA(DWORD size, LPSTR buffer) {
  // One "drive": the file system root, double-NUL terminated.
  static const char drives[] = "/\0";
  if (!buffer || size < sizeof(drives)) return sizeof(drives);
  std::memcpy(buffer, drives, sizeof(drives));
  return sizeof(drives) - 1;
}
UINT GetDriveTypeA(LPCSTR root) { return root ? DRIVE_FIXED : DRIVE_NO_ROOT_DIR; }
BOOL GetVolumeInformationA(LPCSTR, LPSTR name, DWORD name_size, LPDWORD serial, LPDWORD max_comp, LPDWORD flags,
                           LPSTR fs_name, DWORD fs_name_size) {
  if (name && name_size) name[0] = 0;
  if (serial) *serial = 0;
  if (max_comp) *max_comp = 255;
  if (flags) *flags = 0;
  if (fs_name && fs_name_size) lstrcpynA(fs_name, "APFS", (int)fs_name_size);
  return TRUE;
}
BOOL GetDiskFreeSpaceA(LPCSTR root, LPDWORD sectors_per_cluster, LPDWORD bytes_per_sector, LPDWORD free_clusters,
                       LPDWORD total_clusters) {
  struct statfs fs;
  if (statfs(root && *root ? root : ".", &fs) != 0) return FALSE;
  // Report 4 KiB clusters, capped to 32 bits like Windows does for this API.
  unsigned long long block = (unsigned long long)fs.f_bsize;
  unsigned long long free_blocks = (unsigned long long)fs.f_bavail * block / 4096;
  unsigned long long total_blocks = (unsigned long long)fs.f_blocks * block / 4096;
  if (sectors_per_cluster) *sectors_per_cluster = 8;
  if (bytes_per_sector) *bytes_per_sector = 512;
  if (free_clusters) *free_clusters = (DWORD)(free_blocks > 0xFFFFFFFFull ? 0xFFFFFFFFull : free_blocks);
  if (total_clusters) *total_clusters = (DWORD)(total_blocks > 0xFFFFFFFFull ? 0xFFFFFFFFull : total_blocks);
  return TRUE;
}
BOOL GetDiskFreeSpaceExA(LPCSTR dir, PULARGE_INTEGER avail, PULARGE_INTEGER total, PULARGE_INTEGER free_bytes) {
  struct statfs fs;
  if (statfs(dir && *dir ? dir : ".", &fs) != 0) return FALSE;
  if (avail) avail->QuadPart = (unsigned long long)fs.f_bavail * fs.f_bsize;
  if (total) total->QuadPart = (unsigned long long)fs.f_blocks * fs.f_bsize;
  if (free_bytes) free_bytes->QuadPart = (unsigned long long)fs.f_bfree * fs.f_bsize;
  return TRUE;
}

/* ---------------------------------------------------------------- version resources */
DWORD GetFileVersionInfoSizeA(LPCSTR, LPDWORD handle) {
  if (handle) *handle = 0;
  return 0;
}
BOOL GetFileVersionInfoA(LPCSTR, DWORD, DWORD, LPVOID) { return FALSE; }
BOOL VerQueryValueA(LPCVOID, LPCSTR, LPVOID *buffer, UINT *size) {
  if (buffer) *buffer = nullptr;
  if (size) *size = 0;
  return FALSE;
}

/* ---------------------------------------------------------------- dates (en-US short forms) */
int GetDateFormatA(LCID, DWORD flags, const SYSTEMTIME *date, LPCSTR, LPSTR out, int size) {
  SYSTEMTIME now;
  if (!date) {
    GetLocalTime(&now);
    date = &now;
  }
  static const char *months[] = {"January", "February", "March",     "April",   "May",      "June",
                                 "July",    "August",   "September", "October", "November", "December"};
  char tmp[64];
  if (flags & DATE_LONGDATE) {
    int m = (date->wMonth >= 1 && date->wMonth <= 12) ? date->wMonth - 1 : 0;
    std::snprintf(tmp, sizeof(tmp), "%s %d, %d", months[m], date->wDay, date->wYear);
  } else {
    std::snprintf(tmp, sizeof(tmp), "%d/%d/%d", date->wMonth, date->wDay, date->wYear);
  }
  int len = (int)std::strlen(tmp) + 1;
  if (!out || size == 0) return len;
  if (size < len) return 0;
  std::memcpy(out, tmp, (size_t)len);
  return len;
}
int GetTimeFormatA(LCID, DWORD flags, const SYSTEMTIME *time, LPCSTR, LPSTR out, int size) {
  SYSTEMTIME now;
  if (!time) {
    GetLocalTime(&now);
    time = &now;
  }
  char tmp[64];
  if (flags & TIME_FORCE24HOURFORMAT) {
    std::snprintf(tmp, sizeof(tmp), "%02d:%02d:%02d", time->wHour, time->wMinute, time->wSecond);
  } else {
    int h = time->wHour % 12;
    std::snprintf(tmp, sizeof(tmp), "%d:%02d:%02d %s", h ? h : 12, time->wMinute, time->wSecond,
                  time->wHour < 12 ? "AM" : "PM");
  }
  int len = (int)std::strlen(tmp) + 1;
  if (!out || size == 0) return len;
  if (size < len) return 0;
  std::memcpy(out, tmp, (size_t)len);
  return len;
}

/* ---------------------------------------------------------------- resources and windows */
HRSRC FindResourceExA(HMODULE module, LPCSTR type, LPCSTR name, WORD) { return FindResourceA(module, name, type); }
HACCEL LoadAcceleratorsA(HINSTANCE, LPCSTR) { return nullptr; }
int TranslateAcceleratorA(HWND, HACCEL, LPMSG) { return 0; }
HWND FindWindowA(LPCSTR, LPCSTR) { return nullptr; }
HWND GetTopWindow(HWND) { return nullptr; }

/* ---------------------------------------------------------------- consoles */
#define REBEL_STD_HANDLE(n) ((HANDLE)(intptr_t)(0x5D000 + (n)))
BOOL AllocConsole(void) { return TRUE; }
BOOL FreeConsole(void) { return TRUE; }
HANDLE GetStdHandle(DWORD which) {
  switch (which) {
  case STD_INPUT_HANDLE: return REBEL_STD_HANDLE(0);
  case STD_OUTPUT_HANDLE: return REBEL_STD_HANDLE(1);
  case STD_ERROR_HANDLE: return REBEL_STD_HANDLE(2);
  default: return INVALID_HANDLE_VALUE;
  }
}
BOOL SetConsoleTitleA(LPCSTR) { return TRUE; }
BOOL SetConsoleTextAttribute(HANDLE, WORD) { return TRUE; }
BOOL SetConsoleCursorPosition(HANDLE, COORD) { return TRUE; }
BOOL GetConsoleScreenBufferInfo(HANDLE, CONSOLE_SCREEN_BUFFER_INFO *info) {
  if (!info) return FALSE;
  std::memset(info, 0, sizeof(*info));
  info->dwSize.X = info->dwMaximumWindowSize.X = 80;
  info->dwSize.Y = info->dwMaximumWindowSize.Y = 25;
  info->srWindow.Right = 79;
  info->srWindow.Bottom = 24;
  info->wAttributes = FOREGROUND_RED | FOREGROUND_GREEN | FOREGROUND_BLUE;
  return TRUE;
}
BOOL SetConsoleScreenBufferSize(HANDLE, COORD) { return TRUE; }
BOOL SetConsoleWindowInfo(HANDLE, BOOL, const SMALL_RECT *) { return TRUE; }
BOOL SetConsoleCtrlHandler(PHANDLER_ROUTINE, BOOL) { return TRUE; }
BOOL WriteConsoleA(HANDLE console, const void *buffer, DWORD count, LPDWORD written, LPVOID) {
  FILE *out = console == REBEL_STD_HANDLE(2) ? stderr : stdout;
  size_t n = buffer ? std::fwrite(buffer, 1, count, out) : 0;
  std::fflush(out);
  if (written) *written = (DWORD)n;
  return TRUE;
}
BOOL FillConsoleOutputCharacterA(HANDLE, CHAR, DWORD length, COORD, LPDWORD written) {
  if (written) *written = length;
  return TRUE;
}
BOOL FillConsoleOutputAttribute(HANDLE, WORD, DWORD length, COORD, LPDWORD written) {
  if (written) *written = length;
  return TRUE;
}
BOOL GetNumberOfConsoleInputEvents(HANDLE, LPDWORD count) {
  if (count) *count = 0;
  return TRUE;
}

} // extern "C"

/* ---------------------------------------------------------------- more user32/kernel32/shell32 */
#include <poll.h>
#include <termios.h>
#include <cstdarg>

extern "C" {

HGDIOBJ GetStockObject(int) { return nullptr; }
BOOL ValidateRect(HWND, const RECT *) { return TRUE; }
DWORD GetWindowThreadProcessId(HWND, LPDWORD pid) {
  if (pid) *pid = GetCurrentProcessId();
  return 0;
}
DWORD WaitForInputIdle(HANDLE, DWORD) { return WAIT_FAILED; }

DWORD GetTempPathA(DWORD size, LPSTR buffer) {
  const char *tmp = std::getenv("TMPDIR");
  std::string dir = tmp && *tmp ? tmp : "/tmp/";
  if (dir.back() != '/') dir += '/';
  if (!buffer || size <= dir.size()) return (DWORD)dir.size() + 1;
  std::memcpy(buffer, dir.c_str(), dir.size() + 1);
  return (DWORD)dir.size();
}

UINT GetTempFileNameA(LPCSTR dir, LPCSTR prefix, UINT unique, LPSTR out) {
  if (!out) return 0;
  std::string pfx = prefix ? std::string(prefix).substr(0, 3) : "";
  std::string base = dir && *dir ? dir : ".";
  if (base.back() != '/') base += '/';
  if (unique != 0) {
    std::snprintf(out, MAX_PATH, "%s%s%X.tmp", base.c_str(), pfx.c_str(), unique & 0xFFFF);
    return unique;
  }
  // As on Windows, create the file so the name stays taken.
  std::string templ = base + pfx + "XXXXXX";
  std::vector<char> buf(templ.begin(), templ.end());
  buf.push_back(0);
  int fd = mkstemp(buf.data());
  if (fd < 0) return 0;
  close(fd);
  lstrcpynA(out, buf.data(), MAX_PATH);
  return 1;
}

HINSTANCE FindExecutableA(LPCSTR, LPCSTR, LPSTR result) {
  // No file-association lookup; callers then fall back to ShellExecute.
  if (result) result[0] = 0;
  return (HINSTANCE)(intptr_t)2; /* SE_ERR_FNF */
}

/* conio: only the dedicated server's console uses these */
int _kbhit(void) {
  struct pollfd p = {STDIN_FILENO, POLLIN, 0};
  return poll(&p, 1, 0) > 0 && (p.revents & POLLIN);
}
int _getch(void) {
  unsigned char c = 0;
  return read(STDIN_FILENO, &c, 1) == 1 ? c : -1;
}
int _getche(void) {
  int c = _getch();
  if (c >= 0) {
    std::fputc(c, stdout);
    std::fflush(stdout);
  }
  return c;
}
int _cprintf(const char *format, ...) {
  va_list args;
  va_start(args, format);
  int n = std::vprintf(format, args);
  va_end(args);
  std::fflush(stdout);
  return n;
}

} // extern "C"
