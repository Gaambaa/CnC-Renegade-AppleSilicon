/*
** Command & Conquer Renegade(tm) - non-Windows port compatibility layer.
** Licensed under the GNU GPL v3, same as the rest of the code base.
**
** Force-included (clang -include) into every translation unit when building for a
** non-Windows target. It maps MSVC keywords and CRT names onto their POSIX/C++
** equivalents and defines the fixed-size Win32 base types. Keep it C-compatible.
*/
#pragma once
#ifndef REBEL_COMPAT_H
#define REBEL_COMPAT_H

#ifdef _WIN32
#error "rebel_compat.h is only for non-Windows builds"
#endif

#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <wchar.h>
#include <wctype.h>
#ifdef __cplusplus
/* Pulled in before the swprintf/vswprintf renames below. */
#include <cwchar>
#include <string>
#endif
#include <math.h>
#include <errno.h>
#include <alloca.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/types.h>

#ifdef __cplusplus
#include <cstdint>
#include <cmath>
#endif

/* ----------------------------------------------------------------------------
** MSVC keywords and calling conventions
** ------------------------------------------------------------------------- */
#define __cdecl
#define __stdcall
#define __fastcall
#define _cdecl
#define _stdcall
#define cdecl
#define WINAPI
#define APIENTRY
#define CALLBACK
#define PASCAL
#define FAR
#define NEAR
#define IN
#define OUT
#define OPTIONAL
#define __forceinline inline __attribute__((always_inline))
#define _inline inline
#define __int8 char
#define __int16 short
#define __int32 int
#define __int64 long long
#define _int64 long long

#define REBEL_DECLSPEC_dllexport __attribute__((visibility("default")))
#define REBEL_DECLSPEC_dllimport
#define REBEL_DECLSPEC_thread __thread
#define REBEL_DECLSPEC_naked __attribute__((naked))
#define REBEL_DECLSPEC_noreturn __attribute__((noreturn))
#define REBEL_DECLSPEC_novtable
#define __declspec(x) REBEL_DECLSPEC_##x
#define _declspec(x) REBEL_DECLSPEC_##x

/* Microsoft SAL annotations */
#define _In_
#define _In_opt_
#define _Out_
#define _Out_opt_
#define _Inout_
#define _Inout_opt_
#define _In_z_
#define _In_reads_(x)
#define _Out_writes_(x)

#ifndef _MAX_PATH
#define _MAX_PATH 260
#endif
#define _MAX_DRIVE 3
#define _MAX_DIR 256
#define _MAX_FNAME 256
#define _MAX_EXT 256

/* ----------------------------------------------------------------------------
** Win32 base types. They come from DXVK's native headers (include/native/windows),
** which the Direct3D 9 headers also use, so there is a single definition of each.
** Sizes follow Windows (LLP64): DWORD/LONG/ULONG are 32 bits even though `long` is
** 64 bits on macOS/iOS. Only what DXVK leaves out is added here.
** ------------------------------------------------------------------------- */
/* macOS <limits.h> defines PASS_MAX, which collides with ShaderClass::PASS_MAX. */
#include <limits.h>
#undef PASS_MAX
#undef LINE_MAX

#include <windows_base.h>
/* MIDL *_i.c files: use the IID from windows_base.h, not their own (32-bit-only) one. */
#define __IID_DEFINED__
#define CLSID_DEFINED
typedef IID CLSID;

/* COM declaration macros that DXVK's windows_base.h leaves out (used by the d3dx9 headers). */
#ifndef DECLARE_INTERFACE_IID_
#define DECLARE_INTERFACE_IID_(i, b, iid) DECLARE_INTERFACE_(i, b)
#endif
#ifndef STDAPI
#ifdef __cplusplus
#define STDAPI extern "C" HRESULT
#define STDAPI_(t) extern "C" t
#else
#define STDAPI extern HRESULT
#define STDAPI_(t) extern t
#endif
#endif

#ifndef REBEL_WIN32_EXTRA_TYPES
#define REBEL_WIN32_EXTRA_TYPES
typedef BYTE *LPBYTE, *PBYTE;
typedef BOOL *LPBOOL, *PBOOL;
typedef WORD *LPWORD;
typedef DWORD *PDWORD;
typedef uint64_t DWORD64;
typedef ULONG_PTR DWORD_PTR;
typedef UINT_PTR WPARAM;
typedef LONG_PTR LPARAM;
typedef LONG_PTR LRESULT;
typedef char TCHAR;
typedef double DOUBLE;
typedef GUID *LPGUID;
/* Types the d3dx9 headers name in declarations the engine never calls. */
#ifdef __cplusplus
struct IStream;
#else
typedef struct IStream IStream;
#endif
typedef struct _POINTFLOAT {
  FLOAT x, y;
} POINTFLOAT;
typedef struct _GLYPHMETRICSFLOAT {
  FLOAT gmfBlackBoxX, gmfBlackBoxY;
  POINTFLOAT gmfptGlyphOrigin;
  FLOAT gmfCellIncX, gmfCellIncY;
} GLYPHMETRICSFLOAT, *LPGLYPHMETRICSFLOAT;
typedef char *LPTSTR;
typedef const char *LPCTSTR;
#endif

#ifndef TRUE
#define TRUE 1
#endif
#ifndef FALSE
#define FALSE 0
#endif

/* ----------------------------------------------------------------------------
** CRT name mapping
** ------------------------------------------------------------------------- */
#define _stricmp strcasecmp
#define stricmp strcasecmp
#define _strcmpi strcasecmp
#define strcmpi strcasecmp
#define _strnicmp strncasecmp
#define strnicmp strncasecmp
#define _strdup strdup
#define _snprintf snprintf
#define _vsnprintf vsnprintf
#define _wcsicmp wcscasecmp
#define _wcsnicmp wcsncasecmp
#define wcsicmp wcscasecmp
#define wcsnicmp wcsncasecmp
#define _wcsdup wcsdup
#define _access(path, mode) rebel_access(path, mode)
#define _unlink(path) rebel_unlink(path)
#define _getcwd getcwd
#define _chdir(path) rebel_chdir(path)
#define _rmdir(path) rebel_rmdir(path)
#define _fileno fileno
#define _isnan isnan
#define _finite isfinite
#define _hypot hypot
#define _alloca alloca
#define _stat stat
#define _fstat fstat
#define _strtoui64 strtoull
#define _strtoi64 strtoll
#define _atoi64 atoll

#ifdef __cplusplus
extern "C" {
#endif

/* The game builds Windows paths ("data\\svrcfg.ini") and hands them to the C runtime too.
** These wrappers turn the separators into '/' before calling the POSIX function. */
#define REBEL_POSIX_PATH(var, path)                                                            \
  char var[1024];                                                                              \
  do {                                                                                         \
    size_t rebel_i = 0;                                                                        \
    for (; (path) && (path)[rebel_i] && rebel_i + 1 < sizeof(var); ++rebel_i)                 \
      var[rebel_i] = (path)[rebel_i] == '\\' ? '/' : (path)[rebel_i];                          \
    var[rebel_i] = 0;                                                                          \
  } while (0)

static inline FILE *rebel_fopen(const char *path, const char *mode) {
  REBEL_POSIX_PATH(p, path);
  return fopen(p, mode);
}
static inline int rebel_access(const char *path, int mode) {
  REBEL_POSIX_PATH(p, path);
  return access(p, mode);
}
static inline int rebel_unlink(const char *path) {
  REBEL_POSIX_PATH(p, path);
  return unlink(p);
}
static inline int rebel_chdir(const char *path) {
  REBEL_POSIX_PATH(p, path);
  return chdir(p);
}
static inline int rebel_rmdir(const char *path) {
  REBEL_POSIX_PATH(p, path);
  return rmdir(p);
}
static inline int _mkdir(const char *path) {
  REBEL_POSIX_PATH(p, path);
  return mkdir(p, 0755);
}

static inline char *_strupr(char *s) {
  for (char *p = s; p && *p; ++p) *p = (char)toupper((unsigned char)*p);
  return s;
}
static inline char *_strlwr(char *s) {
  for (char *p = s; p && *p; ++p) *p = (char)tolower((unsigned char)*p);
  return s;
}
#define strupr _strupr
#define strlwr _strlwr

static inline char *_rebel_utoa(unsigned long long value, char *buffer, int radix, int negative) {
  char tmp[72];
  int i = 0;
  if (radix < 2 || radix > 36) { buffer[0] = 0; return buffer; }
  do {
    int digit = (int)(value % (unsigned)radix);
    tmp[i++] = (char)(digit < 10 ? '0' + digit : 'a' + digit - 10);
    value /= (unsigned)radix;
  } while (value);
  int j = 0;
  if (negative) buffer[j++] = '-';
  while (i) buffer[j++] = tmp[--i];
  buffer[j] = 0;
  return buffer;
}
static inline char *_itoa(int value, char *buffer, int radix) {
  int neg = (radix == 10 && value < 0);
  return _rebel_utoa(neg ? (unsigned long long)(-(long long)value) : (unsigned int)value, buffer, radix, neg);
}
static inline char *_ltoa(long value, char *buffer, int radix) { return _itoa((int)value, buffer, radix); }
static inline char *_ultoa(unsigned long value, char *buffer, int radix) {
  return _rebel_utoa((unsigned int)value, buffer, radix, 0);
}
static inline char *_i64toa(long long value, char *buffer, int radix) {
  int neg = (radix == 10 && value < 0);
  return _rebel_utoa(neg ? (unsigned long long)(-value) : (unsigned long long)value, buffer, radix, neg);
}
/* MSVC rotates operate on 32-bit `unsigned long`; keep them 32-bit here too. */
static inline uint32_t _lrotl(uint32_t v, int n) { n &= 31; return n ? (v << n) | (v >> (32 - n)) : v; }
static inline uint32_t _lrotr(uint32_t v, int n) { n &= 31; return n ? (v >> n) | (v << (32 - n)) : v; }
static inline uint32_t _rotl(uint32_t v, int n) { return _lrotl(v, n); }
static inline uint32_t _rotr(uint32_t v, int n) { return _lrotr(v, n); }

/* Wide printf with Microsoft semantics: in a wide format "%s"/"%c" take wchar_t strings and
** characters ("%S"/"%C" take narrow ones), the reverse of C99. The engine's wide format
** strings and translated texts are written for Windows, so the format is converted before
** calling vswprintf. Implemented in Platform/win32shim.cpp. */
#ifdef __cplusplus
extern "C" {
#endif
int rebel_vswprintf_ms(wchar_t *buffer, size_t count, const wchar_t *format, va_list args);
int rebel_swprintf_ms(wchar_t *buffer, size_t count, const wchar_t *format, ...);
#ifdef __cplusplus
}
#endif
#define _vsnwprintf rebel_vswprintf_ms
#define _snwprintf rebel_swprintf_ms
/* The engine only calls the size-taking form of swprintf. */
#define swprintf rebel_swprintf_ms
#define vswprintf rebel_vswprintf_ms

static inline int _wtoi(const wchar_t *s) { return s ? (int)wcstol(s, 0, 10) : 0; }
static inline long _wtol(const wchar_t *s) { return s ? (long)wcstol(s, 0, 10) : 0; }
static inline wchar_t *_wcsupr(wchar_t *s) {
  for (wchar_t *p = s; p && *p; ++p) *p = (wchar_t)towupper(*p);
  return s;
}
static inline wchar_t *_wcslwr(wchar_t *s) {
  for (wchar_t *p = s; p && *p; ++p) *p = (wchar_t)towlower(*p);
  return s;
}

/* Implemented in Platform/win32shim.cpp. Accept '/' and '\\' as separators. */
void _splitpath(const char *path, char *drive, char *dir, char *fname, char *ext);
void _makepath(char *path, const char *drive, const char *dir, const char *fname, const char *ext);

#define itoa _itoa
#define ltoa _ltoa
#define ultoa _ultoa

#ifdef __cplusplus
}
#endif

/* fopen(path, mode) with Windows separators. A function-like macro, so only calls change;
** std::fopen keeps working through the using-declaration below. */
#ifdef __cplusplus
#include <cstdio>
namespace std {
using ::rebel_fopen;
}
#endif
#define fopen(path, mode) rebel_fopen(path, mode)

#endif /* REBEL_COMPAT_H */
