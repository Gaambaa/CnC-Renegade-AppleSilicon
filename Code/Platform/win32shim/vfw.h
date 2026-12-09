/* Non-Windows port: stand-in for <vfw.h>. Video for Windows (AVI capture of the debug
** movie recorder, WW3D2/framgrab) does not exist elsewhere; see framgrab_port.cpp. */
#pragma once
#include <windows.h>
typedef void *PAVIFILE;
typedef void *PAVISTREAM;
typedef struct {
  DWORD fccType;
  DWORD fccHandler;
  DWORD dwFlags;
  DWORD dwCaps;
  WORD wPriority;
  WORD wLanguage;
  DWORD dwScale;
  DWORD dwRate;
  DWORD dwStart;
  DWORD dwLength;
  DWORD dwInitialFrames;
  DWORD dwSuggestedBufferSize;
  DWORD dwQuality;
  DWORD dwSampleSize;
  RECT rcFrame;
  DWORD dwEditCount;
  DWORD dwFormatChangeCount;
  char szName[64];
} AVISTREAMINFO;
#define mmioFOURCC(a, b, c, d) ((DWORD)(BYTE)(a) | ((DWORD)(BYTE)(b) << 8) | ((DWORD)(BYTE)(c) << 16) | ((DWORD)(BYTE)(d) << 24))
#define streamtypeVIDEO mmioFOURCC('v', 'i', 'd', 's')

#define OF_WRITE 0x0001
#define OF_CREATE 0x1000
#define AVIIF_KEYFRAME 0x10
#define GMEM_MOVEABLE 0x0002

/* Every call fails, so FrameGrabClass falls back to RAW mode (no output). */
static inline void AVIFileInit(void) {}
static inline void AVIFileExit(void) {}
static inline HRESULT AVIFileOpen(PAVIFILE *f, LPCSTR, UINT, void *) {
  *f = 0;
  return E_FAIL;
}
static inline HRESULT AVIFileCreateStream(PAVIFILE, PAVISTREAM *s, AVISTREAMINFO *) {
  *s = 0;
  return E_FAIL;
}
static inline HRESULT AVIStreamSetFormat(PAVISTREAM, LONG, void *, LONG) { return E_FAIL; }
static inline HRESULT AVIStreamWrite(PAVISTREAM, LONG, LONG, void *, LONG, DWORD, LONG *, LONG *) { return E_FAIL; }
static inline ULONG AVIStreamRelease(PAVISTREAM) { return 0; }
static inline ULONG AVIFileRelease(PAVIFILE) { return 0; }
static inline void *GlobalAllocPtr(UINT, size_t size) { return calloc(1, size); }
static inline void GlobalFreePtr(void *p) { free(p); }
