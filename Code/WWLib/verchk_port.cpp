/*
** Command & Conquer Renegade(tm) - non-Windows port.
** Licensed under the GNU GPL v3, same as the rest of the code base.
**
** verchk.cpp reads Win32 version resources and PE headers. Mach-O binaries have neither,
** so versions read as unknown and executables compare as equal (the game uses the result
** only to decide whether to offer a patch).
*/
#include "verchk.h"

#include <sys/stat.h>
#include <cstring>

bool GetVersionInfo(char *, VS_FIXEDFILEINFO *fileInfo) {
  if (fileInfo) std::memset(fileInfo, 0, sizeof(*fileInfo));
  return false;
}

bool GetFileCreationTime(char *filename, FILETIME *createTime) {
  if (!filename || !createTime) return false;
  struct stat st;
  if (stat(filename, &st) != 0) return false;
#ifdef __APPLE__
  const struct timespec &when = st.st_birthtimespec;
#else
  const struct timespec &when = st.st_mtim;
#endif
  // FILETIME: 100 ns intervals since 1601-01-01.
  unsigned long long ticks =
      (unsigned long long)when.tv_sec * 10000000ull + (unsigned long long)when.tv_nsec / 100ull + 116444736000000000ull;
  createTime->dwLowDateTime = (DWORD)ticks;
  createTime->dwHighDateTime = (DWORD)(ticks >> 32);
  return true;
}

int Compare_EXE_Version(int, const char *) { return 0; }
