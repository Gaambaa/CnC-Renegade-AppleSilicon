/*
** Command & Conquer Renegade(tm) - non-Windows port.
** Licensed under the GNU GPL v3, same as the rest of the code base.
**
** POSIX implementations of the small Win32 subset declared in win32shim/windows.h.
*/
#include <windows.h>

#include "win32shim_internal.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <mutex>
#include <new>
#include <string>
#include <thread>

#include <dirent.h>
#include <fcntl.h>
#include <fnmatch.h>
#include <libgen.h>
#include <pthread.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>

#ifdef __APPLE__
#include <mach-o/dyld.h>
#include <sys/sysctl.h>
#endif

namespace {

thread_local DWORD g_last_error = 0;

using Clock = std::chrono::steady_clock;
// Process start for GetTickCount. A function-local static: game objects with static storage
// read the clock from their constructors, before a global here would be initialised.
Clock::time_point Start_Time() {
  static const Clock::time_point start = Clock::now();
  return start;
}

// Convert a Windows path ("data\\foo.mix") into a POSIX one.
std::string to_posix_path(const char *path) {
  std::string out = path ? path : "";
  for (char &c : out) {
    if (c == '\\') c = '/';
  }
  return out;
}

// Seconds since 1970 <-> 100ns intervals since 1601.
constexpr uint64_t kEpochDelta = 116444736000000000ULL;

FILETIME to_filetime(const struct timespec &ts) {
  uint64_t v = (uint64_t)ts.tv_sec * 10000000ULL + (uint64_t)ts.tv_nsec / 100ULL + kEpochDelta;
  FILETIME ft;
  ft.dwLowDateTime = (DWORD)(v & 0xffffffffu);
  ft.dwHighDateTime = (DWORD)(v >> 32);
  return ft;
}

uint64_t filetime_value(const FILETIME *ft) { return ((uint64_t)ft->dwHighDateTime << 32) | ft->dwLowDateTime; }

void fill_systemtime(const struct tm &t, int ms, LPSYSTEMTIME out) {
  out->wYear = (WORD)(t.tm_year + 1900);
  out->wMonth = (WORD)(t.tm_mon + 1);
  out->wDayOfWeek = (WORD)t.tm_wday;
  out->wDay = (WORD)t.tm_mday;
  out->wHour = (WORD)t.tm_hour;
  out->wMinute = (WORD)t.tm_min;
  out->wSecond = (WORD)t.tm_sec;
  out->wMilliseconds = (WORD)ms;
}

using rebel_shim::HandleKind;

struct FileHandle {
  HandleKind kind = HandleKind::File;
  FILE *fp = nullptr;
};

struct FindHandle {
  DIR *dir;
  std::string directory;
  std::string pattern;
};

DWORD attributes_from_stat(const struct stat &st, const char *name) {
  DWORD attr = 0;
  if (S_ISDIR(st.st_mode)) attr |= FILE_ATTRIBUTE_DIRECTORY;
  if (!(st.st_mode & S_IWUSR)) attr |= FILE_ATTRIBUTE_READONLY;
  const char *base = strrchr(name, '/');
  base = base ? base + 1 : name;
  if (base[0] == '.' && strcmp(base, ".") != 0 && strcmp(base, "..") != 0) attr |= FILE_ATTRIBUTE_HIDDEN;
  return attr ? attr : FILE_ATTRIBUTE_NORMAL;
}

bool next_match(FindHandle *fh, LPWIN32_FIND_DATA data) {
  while (struct dirent *ent = readdir(fh->dir)) {
    if (fnmatch(fh->pattern.c_str(), ent->d_name, FNM_CASEFOLD) != 0) continue;
    std::string full = fh->directory + ent->d_name;
    struct stat st;
    if (stat(full.c_str(), &st) != 0) continue;
    memset(data, 0, sizeof(*data));
    data->dwFileAttributes = attributes_from_stat(st, full.c_str());
    data->nFileSizeLow = (DWORD)(st.st_size & 0xffffffffu);
    data->nFileSizeHigh = (DWORD)((uint64_t)st.st_size >> 32);
#ifdef __APPLE__
    data->ftLastWriteTime = to_filetime(st.st_mtimespec);
    data->ftCreationTime = to_filetime(st.st_birthtimespec);
    data->ftLastAccessTime = to_filetime(st.st_atimespec);
#else
    data->ftLastWriteTime = to_filetime(st.st_mtim);
    data->ftCreationTime = data->ftLastWriteTime;
    data->ftLastAccessTime = to_filetime(st.st_atim);
#endif
    snprintf(data->cFileName, sizeof(data->cFileName), "%s", ent->d_name);
    return true;
  }
  return false;
}

} // namespace

extern "C" {

/* ---------------------------------------------------------------- time */
DWORD GetTickCount(void) {
  return (DWORD)std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - Start_Time()).count();
}
DWORD timeGetTime(void) { return GetTickCount(); }
DWORD timeBeginPeriod(UINT) { return 0; }
DWORD timeEndPeriod(UINT) { return 0; }

BOOL QueryPerformanceCounter(LARGE_INTEGER *count) {
  count->QuadPart = std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now().time_since_epoch()).count();
  return TRUE;
}
BOOL QueryPerformanceFrequency(LARGE_INTEGER *freq) {
  freq->QuadPart = 1000000000LL;
  return TRUE;
}
void Sleep(DWORD ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }

void GetLocalTime(LPSYSTEMTIME out) {
  struct timeval tv;
  gettimeofday(&tv, nullptr);
  struct tm t;
  localtime_r(&tv.tv_sec, &t);
  fill_systemtime(t, (int)(tv.tv_usec / 1000), out);
}
void GetSystemTime(LPSYSTEMTIME out) {
  struct timeval tv;
  gettimeofday(&tv, nullptr);
  struct tm t;
  gmtime_r(&tv.tv_sec, &t);
  fill_systemtime(t, (int)(tv.tv_usec / 1000), out);
}

/* ---------------------------------------------------------------- threads & sync */
// The game replaces the global operator new with its memory logger, and that logger guards
// itself with a CRITICAL_SECTION: allocating the mutex with new would recurse forever.
void InitializeCriticalSection(LPCRITICAL_SECTION cs) {
  void *mem = std::malloc(sizeof(std::recursive_mutex));
  cs->impl = new (mem) std::recursive_mutex();
}
void DeleteCriticalSection(LPCRITICAL_SECTION cs) {
  auto *m = static_cast<std::recursive_mutex *>(cs->impl);
  if (m) {
    m->~recursive_mutex();
    std::free(m);
  }
  cs->impl = nullptr;
}
void EnterCriticalSection(LPCRITICAL_SECTION cs) { static_cast<std::recursive_mutex *>(cs->impl)->lock(); }
BOOL TryEnterCriticalSection(LPCRITICAL_SECTION cs) {
  return static_cast<std::recursive_mutex *>(cs->impl)->try_lock() ? TRUE : FALSE;
}
void LeaveCriticalSection(LPCRITICAL_SECTION cs) { static_cast<std::recursive_mutex *>(cs->impl)->unlock(); }

LONG InterlockedIncrement(LONG volatile *v) { return __atomic_add_fetch(v, 1, __ATOMIC_SEQ_CST); }
LONG InterlockedDecrement(LONG volatile *v) { return __atomic_sub_fetch(v, 1, __ATOMIC_SEQ_CST); }
LONG InterlockedExchange(LONG volatile *t, LONG v) { return __atomic_exchange_n(t, v, __ATOMIC_SEQ_CST); }
LONG InterlockedExchangeAdd(LONG volatile *t, LONG v) { return __atomic_fetch_add(t, v, __ATOMIC_SEQ_CST); }
LONG InterlockedCompareExchange(LONG volatile *d, LONG exchange, LONG comparand) {
  __atomic_compare_exchange_n(d, &comparand, exchange, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
  return comparand;
}

DWORD GetCurrentThreadId(void) {
#ifdef __APPLE__
  uint64_t tid = 0;
  pthread_threadid_np(nullptr, &tid);
  return (DWORD)tid;
#else
  return (DWORD)(uintptr_t)pthread_self();
#endif
}
DWORD GetCurrentProcessId(void) { return (DWORD)getpid(); }
HANDLE GetCurrentThread(void) { return (HANDLE)(intptr_t)-2; }
HANDLE GetCurrentProcess(void) { return (HANDLE)(intptr_t)-1; }

BOOL CloseHandle(HANDLE handle) {
  if (!handle || handle == INVALID_HANDLE_VALUE) return FALSE;
  auto *fh = static_cast<FileHandle *>(handle);
  if (fh->kind != HandleKind::File) {
    if (rebel_shim::Close_Sync_Handle(handle)) return TRUE;
    fprintf(stderr, "[win32shim] CloseHandle on unknown handle %p\n", handle);
    return FALSE;
  }
  if (fh->fp) fclose(fh->fp);
  delete fh;
  return TRUE;
}

/* ---------------------------------------------------------------- debug / misc */
void OutputDebugStringA(LPCSTR text) {
  if (text) fputs(text, stderr);
}
BOOL IsDebuggerPresent(void) {
#ifdef __APPLE__
  int mib[4] = {CTL_KERN, KERN_PROC, KERN_PROC_PID, getpid()};
  struct kinfo_proc info;
  size_t size = sizeof(info);
  memset(&info, 0, sizeof(info));
  if (sysctl(mib, 4, &info, &size, nullptr, 0) != 0) return FALSE;
  return (info.kp_proc.p_flag & P_TRACED) ? TRUE : FALSE;
#else
  return FALSE;
#endif
}
void DebugBreak(void) { __builtin_debugtrap(); }
DWORD GetLastError(void) { return g_last_error; }
void SetLastError(DWORD error) { g_last_error = error; }

int MessageBoxA(HWND, LPCSTR text, LPCSTR caption, UINT type) {
  // TODO(port): route through SDL_ShowMessageBox once the SDL platform layer exists.
  fprintf(stderr, "[MessageBox] %s: %s\n", caption ? caption : "", text ? text : "");
  return (type & MB_YESNO) ? IDYES : IDOK;
}

/* ---------------------------------------------------------------- modules */
DWORD GetModuleFileNameA(HMODULE, LPSTR filename, DWORD size) {
  if (!filename || size == 0) return 0;
#ifdef __APPLE__
  uint32_t len = size;
  if (_NSGetExecutablePath(filename, &len) != 0) {
    filename[0] = 0;
    return 0;
  }
  return (DWORD)strlen(filename);
#else
  ssize_t n = readlink("/proc/self/exe", filename, size - 1);
  if (n < 0) n = 0;
  filename[n] = 0;
  return (DWORD)n;
#endif
}
HMODULE GetModuleHandleA(LPCSTR) { return (HMODULE)(intptr_t)1; }

/* ---------------------------------------------------------------- files */
HANDLE CreateFileA(LPCSTR name, DWORD access, DWORD, LPSECURITY_ATTRIBUTES, DWORD disposition, DWORD, HANDLE) {
  std::string path = to_posix_path(name);
  bool exists = ::access(path.c_str(), F_OK) == 0;
  const char *mode = nullptr;
  bool rd = access & GENERIC_READ, wr = access & GENERIC_WRITE;

  switch (disposition) {
  case CREATE_NEW:
    if (exists) {
      g_last_error = ERROR_ALREADY_EXISTS;
      return INVALID_HANDLE_VALUE;
    }
    mode = rd ? "w+b" : "wb";
    break;
  case CREATE_ALWAYS:
    mode = rd ? "w+b" : "wb";
    break;
  case OPEN_EXISTING:
    if (!exists) {
      g_last_error = ERROR_FILE_NOT_FOUND;
      return INVALID_HANDLE_VALUE;
    }
    mode = wr ? "r+b" : "rb";
    break;
  case OPEN_ALWAYS:
    mode = exists ? (wr ? "r+b" : "rb") : (rd ? "w+b" : "wb");
    break;
  case TRUNCATE_EXISTING:
    if (!exists) {
      g_last_error = ERROR_FILE_NOT_FOUND;
      return INVALID_HANDLE_VALUE;
    }
    mode = "w+b";
    break;
  default:
    return INVALID_HANDLE_VALUE;
  }

  FILE *fp = fopen(path.c_str(), mode);
  if (!fp) {
    g_last_error = ERROR_FILE_NOT_FOUND;
    return INVALID_HANDLE_VALUE;
  }
  auto *fh = new FileHandle;
  fh->fp = fp;
  return fh;
}

BOOL ReadFile(HANDLE file, LPVOID buffer, DWORD to_read, LPDWORD read, void *) {
  auto *fh = static_cast<FileHandle *>(file);
  size_t n = fread(buffer, 1, to_read, fh->fp);
  if (read) *read = (DWORD)n;
  return (n == to_read || feof(fh->fp)) ? TRUE : FALSE;
}

BOOL WriteFile(HANDLE file, LPCVOID buffer, DWORD to_write, LPDWORD written, void *) {
  auto *fh = static_cast<FileHandle *>(file);
  size_t n = fwrite(buffer, 1, to_write, fh->fp);
  if (written) *written = (DWORD)n;
  return n == to_write ? TRUE : FALSE;
}

DWORD SetFilePointer(HANDLE file, LONG distance, LONG *distance_high, DWORD method) {
  auto *fh = static_cast<FileHandle *>(file);
  int64_t offset = distance_high ? (((int64_t)*distance_high << 32) | (uint32_t)distance) : distance;
  int whence = method == FILE_CURRENT ? SEEK_CUR : method == FILE_END ? SEEK_END : SEEK_SET;
  if (fseeko(fh->fp, offset, whence) != 0) return INVALID_SET_FILE_POINTER;
  int64_t pos = ftello(fh->fp);
  if (distance_high) *distance_high = (LONG)(pos >> 32);
  return (DWORD)(pos & 0xffffffffu);
}

DWORD GetFileSize(HANDLE file, LPDWORD high) {
  auto *fh = static_cast<FileHandle *>(file);
  struct stat st;
  if (fstat(fileno(fh->fp), &st) != 0) return 0xFFFFFFFFu;
  if (high) *high = (DWORD)((uint64_t)st.st_size >> 32);
  return (DWORD)(st.st_size & 0xffffffffu);
}

BOOL GetFileTime(HANDLE file, LPFILETIME creation, LPFILETIME access, LPFILETIME write) {
  auto *fh = static_cast<FileHandle *>(file);
  struct stat st;
  if (fstat(fileno(fh->fp), &st) != 0) return FALSE;
#ifdef __APPLE__
  if (creation) *creation = to_filetime(st.st_birthtimespec);
  if (access) *access = to_filetime(st.st_atimespec);
  if (write) *write = to_filetime(st.st_mtimespec);
#else
  if (creation) *creation = to_filetime(st.st_mtim);
  if (access) *access = to_filetime(st.st_atim);
  if (write) *write = to_filetime(st.st_mtim);
#endif
  return TRUE;
}

BOOL SetFileTime(HANDLE, const FILETIME *, const FILETIME *, const FILETIME *) {
  return TRUE; // TODO(port): futimens; only used by tools/patching.
}

BOOL DeleteFileA(LPCSTR name) { return unlink(to_posix_path(name).c_str()) == 0 ? TRUE : FALSE; }

BOOL CreateDirectoryA(LPCSTR name, LPSECURITY_ATTRIBUTES) {
  if (mkdir(to_posix_path(name).c_str(), 0755) == 0) return TRUE;
  g_last_error = errno == EEXIST ? ERROR_ALREADY_EXISTS : ERROR_FILE_NOT_FOUND;
  return FALSE;
}

BOOL MoveFileA(LPCSTR from, LPCSTR to) {
  std::string dst = to_posix_path(to);
  if (::access(dst.c_str(), F_OK) == 0) {
    g_last_error = ERROR_ALREADY_EXISTS;
    return FALSE;
  }
  return rename(to_posix_path(from).c_str(), dst.c_str()) == 0 ? TRUE : FALSE;
}

BOOL CopyFileA(LPCSTR from, LPCSTR to, BOOL fail_if_exists) {
  std::string src = to_posix_path(from), dst = to_posix_path(to);
  if (fail_if_exists && ::access(dst.c_str(), F_OK) == 0) {
    g_last_error = ERROR_ALREADY_EXISTS;
    return FALSE;
  }
  FILE *in = fopen(src.c_str(), "rb");
  if (!in) return FALSE;
  FILE *out = fopen(dst.c_str(), "wb");
  if (!out) {
    fclose(in);
    return FALSE;
  }
  char buf[64 * 1024];
  size_t n;
  bool ok = true;
  while ((n = fread(buf, 1, sizeof(buf), in)) > 0) {
    if (fwrite(buf, 1, n, out) != n) {
      ok = false;
      break;
    }
  }
  fclose(in);
  fclose(out);
  return ok ? TRUE : FALSE;
}

DWORD GetFileAttributesA(LPCSTR name) {
  std::string path = to_posix_path(name);
  struct stat st;
  if (stat(path.c_str(), &st) != 0) return INVALID_FILE_ATTRIBUTES;
  return attributes_from_stat(st, path.c_str());
}

BOOL SetFileAttributesA(LPCSTR name, DWORD attributes) {
  std::string path = to_posix_path(name);
  struct stat st;
  if (stat(path.c_str(), &st) != 0) return FALSE;
  mode_t mode = st.st_mode;
  if (attributes & FILE_ATTRIBUTE_READONLY)
    mode &= ~(mode_t)(S_IWUSR | S_IWGRP | S_IWOTH);
  else
    mode |= S_IWUSR;
  return chmod(path.c_str(), mode) == 0 ? TRUE : FALSE;
}

DWORD GetCurrentDirectoryA(DWORD size, LPSTR buffer) {
  if (!getcwd(buffer, size)) return 0;
  return (DWORD)strlen(buffer);
}
BOOL SetCurrentDirectoryA(LPCSTR path) { return chdir(to_posix_path(path).c_str()) == 0 ? TRUE : FALSE; }

HANDLE FindFirstFileA(LPCSTR pattern, LPWIN32_FIND_DATA data) {
  std::string path = to_posix_path(pattern);
  size_t slash = path.rfind('/');
  auto *fh = new FindHandle;
  fh->directory = slash == std::string::npos ? std::string("./") : path.substr(0, slash + 1);
  fh->pattern = slash == std::string::npos ? path : path.substr(slash + 1);
  if (fh->pattern == "*.*") fh->pattern = "*";
  fh->dir = opendir(fh->directory.c_str());
  if (!fh->dir || !next_match(fh, data)) {
    if (fh->dir) closedir(fh->dir);
    delete fh;
    g_last_error = ERROR_FILE_NOT_FOUND;
    return INVALID_HANDLE_VALUE;
  }
  return fh;
}

BOOL FindNextFileA(HANDLE find, LPWIN32_FIND_DATA data) {
  return next_match(static_cast<FindHandle *>(find), data) ? TRUE : FALSE;
}

BOOL FindClose(HANDLE find) {
  if (!find || find == INVALID_HANDLE_VALUE) return FALSE;
  auto *fh = static_cast<FindHandle *>(find);
  if (fh->dir) closedir(fh->dir);
  delete fh;
  return TRUE;
}

BOOL FileTimeToLocalFileTime(const FILETIME *in, LPFILETIME out) {
  // The load/save screens show file times; shift them by the local UTC offset at that moment.
  uint64_t v = filetime_value(in);
  if (v >= kEpochDelta) {
    time_t secs = (time_t)((v - kEpochDelta) / 10000000ULL);
    struct tm t;
    localtime_r(&secs, &t);
    v += (uint64_t)((int64_t)t.tm_gmtoff * 10000000LL);
  }
  out->dwLowDateTime = (DWORD)(v & 0xFFFFFFFFu);
  out->dwHighDateTime = (DWORD)(v >> 32);
  return TRUE;
}

BOOL FileTimeToSystemTime(const FILETIME *in, LPSYSTEMTIME out) {
  uint64_t v = filetime_value(in);
  if (v < kEpochDelta) return FALSE;
  v -= kEpochDelta;
  time_t secs = (time_t)(v / 10000000ULL);
  struct tm t;
  gmtime_r(&secs, &t);
  fill_systemtime(t, (int)((v % 10000000ULL) / 10000ULL), out);
  return TRUE;
}

BOOL SystemTimeToFileTime(const SYSTEMTIME *in, LPFILETIME out) {
  struct tm t;
  memset(&t, 0, sizeof(t));
  t.tm_year = in->wYear - 1900;
  t.tm_mon = in->wMonth - 1;
  t.tm_mday = in->wDay;
  t.tm_hour = in->wHour;
  t.tm_min = in->wMinute;
  t.tm_sec = in->wSecond;
  struct timespec ts;
  ts.tv_sec = timegm(&t);
  ts.tv_nsec = (long)in->wMilliseconds * 1000000L;
  *out = to_filetime(ts);
  return TRUE;
}

LONG CompareFileTime(const FILETIME *a, const FILETIME *b) {
  uint64_t va = filetime_value(a), vb = filetime_value(b);
  return va < vb ? -1 : va > vb ? 1 : 0;
}

/* ---------------------------------------------------------------- strings */
// TODO(port): phase 1 replaces WCHAR with char16_t; these then become UTF-8 <-> UTF-16.
int MultiByteToWideChar(UINT, DWORD, LPCSTR src, int src_len, LPWSTR dst, int dst_len) {
  if (src_len < 0) src_len = (int)strlen(src) + 1;
  if (dst_len == 0) return src_len;
  int n = src_len < dst_len ? src_len : dst_len;
  for (int i = 0; i < n; ++i) dst[i] = (WCHAR)(unsigned char)src[i];
  return n;
}

int WideCharToMultiByte(UINT, DWORD, LPCWSTR src, int src_len, LPSTR dst, int dst_len, LPCSTR default_char,
                        LPBOOL used_default) {
  if (src_len < 0) src_len = (int)wcslen(src) + 1;
  if (dst_len == 0) return src_len;
  int n = src_len < dst_len ? src_len : dst_len;
  BOOL lossy = FALSE;
  for (int i = 0; i < n; ++i) {
    if (src[i] > 0xff) {
      dst[i] = default_char ? *default_char : '?';
      lossy = TRUE;
    } else {
      dst[i] = (char)src[i];
    }
  }
  if (used_default) *used_default = lossy;
  return n;
}

/* ---------------------------------------------------------------- CRT path helpers */
void _splitpath(const char *path, char *drive, char *dir, char *fname, char *ext) {
  if (drive) drive[0] = 0;
  if (dir) dir[0] = 0;
  if (fname) fname[0] = 0;
  if (ext) ext[0] = 0;
  if (!path) return;

  const char *p = path;
  if (isalpha((unsigned char)p[0]) && p[1] == ':') {
    if (drive) {
      drive[0] = p[0];
      drive[1] = ':';
      drive[2] = 0;
    }
    p += 2;
  }
  const char *last_sep = nullptr;
  for (const char *c = p; *c; ++c) {
    if (*c == '/' || *c == '\\') last_sep = c;
  }
  const char *name = last_sep ? last_sep + 1 : p;
  if (dir && last_sep) {
    size_t n = (size_t)(name - p);
    if (n >= _MAX_DIR) n = _MAX_DIR - 1;
    memcpy(dir, p, n);
    dir[n] = 0;
  }
  const char *dot = strrchr(name, '.');
  size_t name_len = dot ? (size_t)(dot - name) : strlen(name);
  if (fname) {
    if (name_len >= _MAX_FNAME) name_len = _MAX_FNAME - 1;
    memcpy(fname, name, name_len);
    fname[name_len] = 0;
  }
  if (ext && dot) snprintf(ext, _MAX_EXT, "%s", dot);
}

void _makepath(char *path, const char *drive, const char *dir, const char *fname, const char *ext) {
  path[0] = 0;
  if (drive && *drive) strcat(path, drive);
  if (dir && *dir) {
    strcat(path, dir);
    char last = dir[strlen(dir) - 1];
    if (last != '/' && last != '\\') strcat(path, "/");
  }
  if (fname) strcat(path, fname);
  if (ext && *ext) {
    if (*ext != '.') strcat(path, ".");
    strcat(path, ext);
  }
}

} // extern "C"

/* ---------------------------------------------------------------- resources
** No Win32 resource section outside Windows: resources are compiled into the program as C++
** tables (Platform/resources/rc_dialogs.py) that register themselves at static-init time.
** An HRSRC is a pointer to the table entry; the HGLOBAL LoadResource returns is the data. */
#include "rebel_resources.h"

static RebelResourceTable *g_resource_tables = nullptr; // constant-initialized

extern "C" void Rebel_Register_Resources(RebelResourceTable *table) {
  table->next = g_resource_tables;
  g_resource_tables = table;
}

static const RebelResource *Find_Rebel_Resource(LPCSTR name, LPCSTR type) {
  // Only ordinal names and types are compiled in (all the game asks for).
  if (!IS_INTRESOURCE(name) || !IS_INTRESOURCE(type)) return nullptr;
  unsigned id = (unsigned)(uintptr_t)name;
  unsigned rt = (unsigned)(uintptr_t)type;
  for (RebelResourceTable *t = g_resource_tables; t; t = t->next)
    for (size_t i = 0; i < t->count; ++i)
      if (t->entries[i].type == rt && t->entries[i].id == id) return &t->entries[i];
  return nullptr;
}

extern "C" {
HRSRC FindResourceA(HMODULE, LPCSTR name, LPCSTR type) {
  const RebelResource *res = Find_Rebel_Resource(name, type);
  if (!res) {
    if (IS_INTRESOURCE(name))
      fprintf(stderr, "[win32shim] FindResource(#%u, type %u): not compiled in\n", (unsigned)(uintptr_t)name,
              IS_INTRESOURCE(type) ? (unsigned)(uintptr_t)type : 0u);
    else
      fprintf(stderr, "[win32shim] FindResource(%s): not compiled in\n", name);
  }
  return (HRSRC)res;
}
HGLOBAL LoadResource(HMODULE, HRSRC resource) {
  return resource ? (HGLOBAL)((const RebelResource *)resource)->data : nullptr;
}
LPVOID LockResource(HGLOBAL data) { return data; }
DWORD SizeofResource(HMODULE, HRSRC resource) {
  return resource ? ((const RebelResource *)resource)->size : 0;
}
BOOL FreeResource(HGLOBAL) { return TRUE; }
}

/* ---------------------------------------------------------------- Microsoft-style wide printf */
#undef vswprintf
#undef swprintf
#include <cwchar>
#include <vector>

namespace {
// Rewrites a Microsoft wide format into a C99 one: %s/%c -> %ls/%lc, %S/%C -> %s/%c,
// %hs/%hc -> %s/%c, %I64 -> %ll.
std::vector<wchar_t> convert_ms_wide_format(const wchar_t *fmt) {
  std::vector<wchar_t> out;
  if (!fmt) {
    out.push_back(0);
    return out;
  }
  for (const wchar_t *p = fmt; *p;) {
    if (*p != L'%') {
      out.push_back(*p++);
      continue;
    }
    out.push_back(*p++); // '%'
    if (*p == L'%') {
      out.push_back(*p++);
      continue;
    }
    while (*p && wcschr(L"-+ #0123456789.*", *p)) out.push_back(*p++);
    if (*p == L'h' && (p[1] == L's' || p[1] == L'c')) {
      ++p;
      out.push_back(*p++);
    } else if (*p == L'l' && (p[1] == L's' || p[1] == L'c')) {
      out.push_back(*p++);
      out.push_back(*p++);
    } else if (*p == L's' || *p == L'c') {
      out.push_back(L'l');
      out.push_back(*p++);
    } else if (*p == L'S' || *p == L'C') {
      out.push_back(*p == L'S' ? L's' : L'c');
      ++p;
    } else if (*p == L'I' && p[1] == L'6' && p[2] == L'4') {
      p += 3;
      out.push_back(L'l');
      out.push_back(L'l');
    } else if (*p == L'I' && p[1] == L'3' && p[2] == L'2') {
      p += 3;
    }
  }
  out.push_back(0);
  return out;
}
} // namespace

extern "C" int rebel_vswprintf_ms(wchar_t *buffer, size_t count, const wchar_t *format, va_list args) {
  std::vector<wchar_t> fmt = convert_ms_wide_format(format);
  return vswprintf(buffer, count, fmt.data(), args);
}

extern "C" int rebel_swprintf_ms(wchar_t *buffer, size_t count, const wchar_t *format, ...) {
  va_list args;
  va_start(args, format);
  int r = rebel_vswprintf_ms(buffer, count, format, args);
  va_end(args);
  return r;
}

/* ---------------------------------------------------------------- BSTR (Westwood Online code only) */
#include <rebel_com.h>
extern "C" {
// Layout as on Windows: a 32-bit byte length precedes the characters.
BSTR SysAllocString(const OLECHAR *s) {
  if (!s) return nullptr;
  size_t len = wcslen(s);
  auto *mem = static_cast<uint32_t *>(malloc(sizeof(uint32_t) + (len + 1) * sizeof(OLECHAR)));
  if (!mem) return nullptr;
  *mem = (uint32_t)(len * sizeof(OLECHAR));
  BSTR str = reinterpret_cast<BSTR>(mem + 1);
  memcpy(str, s, (len + 1) * sizeof(OLECHAR));
  return str;
}
void SysFreeString(BSTR s) {
  if (s) free(reinterpret_cast<uint32_t *>(s) - 1);
}
UINT SysStringLen(BSTR s) { return s ? reinterpret_cast<uint32_t *>(s)[-1] / sizeof(OLECHAR) : 0; }
}
