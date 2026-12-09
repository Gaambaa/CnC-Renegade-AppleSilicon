/*
** Command & Conquer Renegade(tm) - non-Windows port.
** Licensed under the GNU GPL v3, same as the rest of the code base.
**
** The GDI subset the engine needs, on CoreText/CoreGraphics (macOS and iOS):
** fonts, memory DCs, 24-bit DIB sections and ExtTextOutW. The engine draws each glyph
** white-on-black into a DIB and reads the coverage back (render2dsentence.cpp).
*/
#include <windows.h>

#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#ifdef __APPLE__
// DXVK's windows_base.h defines `interface` as `struct`, which breaks the IOKit headers.
#pragma push_macro("interface")
#undef interface
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <CoreText/CoreText.h>
#pragma pop_macro("interface")
#endif

namespace {

enum : uint32_t { kDCMagic = 0x47444344, kFontMagic = 0x47464e54, kBitmapMagic = 0x47424d50 };

struct GdiFont {
  uint32_t magic = kFontMagic;
#ifdef __APPLE__
  CTFontRef font = nullptr;
#endif
  int ascent = 0, descent = 0, leading = 0, height = 0, ave_width = 0, max_width = 0;
  int weight = FW_NORMAL;
  bool antialias = true;
};

struct GdiBitmap {
  uint32_t magic = kBitmapMagic;
  int width = 0, height = 0, bpp = 24, stride = 0;
  bool top_down = true;
  std::vector<uint8_t> bits;
};

struct GdiDC {
  uint32_t magic = kDCMagic;
  GdiFont *font = nullptr;
  GdiBitmap *bitmap = nullptr;
  COLORREF text = RGB(0, 0, 0);
  COLORREF bk = RGB(255, 255, 255);
  int bk_mode = OPAQUE;
};

GdiDC g_screen_dc; // what GetDC returns

GdiDC *as_dc(HDC h) {
  auto *dc = static_cast<GdiDC *>(h);
  return (dc && dc->magic == kDCMagic) ? dc : nullptr;
}

#ifdef __APPLE__
// wchar_t is UTF-32 here; CoreText wants UTF-16.
CFStringRef make_cfstring(const wchar_t *text, int count) {
  std::vector<UniChar> utf16;
  utf16.reserve((size_t)count);
  for (int i = 0; i < count; ++i) {
    uint32_t c = (uint32_t)text[i];
    if (c >= 0x10000 && c <= 0x10FFFF) {
      c -= 0x10000;
      utf16.push_back((UniChar)(0xD800 + (c >> 10)));
      utf16.push_back((UniChar)(0xDC00 + (c & 0x3FF)));
    } else {
      utf16.push_back((UniChar)c);
    }
  }
  return CFStringCreateWithCharacters(kCFAllocatorDefault, utf16.data(), (CFIndex)utf16.size());
}

CTLineRef make_line(GdiFont *font, const wchar_t *text, int count) {
  CFStringRef str = make_cfstring(text, count);
  const void *keys[] = {kCTFontAttributeName, kCTForegroundColorFromContextAttributeName};
  const void *values[] = {font->font, kCFBooleanTrue};
  CFDictionaryRef attrs = CFDictionaryCreate(kCFAllocatorDefault, keys, values, 2, &kCFTypeDictionaryKeyCallBacks,
                                             &kCFTypeDictionaryValueCallBacks);
  CFAttributedStringRef astr = CFAttributedStringCreate(kCFAllocatorDefault, str, attrs);
  CTLineRef line = CTLineCreateWithAttributedString(astr);
  CFRelease(astr);
  CFRelease(attrs);
  CFRelease(str);
  return line;
}
#endif

void fill_rect(GdiBitmap *bmp, const RECT &r, COLORREF color) {
  if (!bmp || bmp->bpp != 24) return;
  int x0 = std::max(0, (int)r.left), x1 = std::min(bmp->width, (int)r.right);
  int y0 = std::max(0, (int)r.top), y1 = std::min(bmp->height, (int)r.bottom);
  for (int y = y0; y < y1; ++y) {
    int row = bmp->top_down ? y : (bmp->height - 1 - y);
    uint8_t *p = bmp->bits.data() + (size_t)row * bmp->stride + (size_t)x0 * 3;
    for (int x = x0; x < x1; ++x, p += 3) {
      p[0] = GetBValue(color);
      p[1] = GetGValue(color);
      p[2] = GetRValue(color);
    }
  }
}

} // namespace

extern "C" {

HDC GetDC(HWND) { return &g_screen_dc; }
int ReleaseDC(HWND, HDC) { return 1; }

HDC CreateCompatibleDC(HDC) { return new GdiDC; }

BOOL DeleteDC(HDC h) {
  GdiDC *dc = as_dc(h);
  if (!dc || dc == &g_screen_dc) return FALSE;
  dc->magic = 0;
  delete dc;
  return TRUE;
}

HFONT CreateFontA(int height, int, int, int, int weight, DWORD italic, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD quality,
                  DWORD, LPCSTR face_name) {
  auto *f = new GdiFont;
  f->weight = weight;
  f->antialias = quality != NONANTIALIASED_QUALITY;
#ifdef __APPLE__
  // Negative height: character (em) height in pixels. Positive: cell height (em + internal leading).
  CGFloat size = (CGFloat)(height < 0 ? -height : (height > 0 ? height : 12));
  CFStringRef name = CFStringCreateWithCString(kCFAllocatorDefault, face_name && *face_name ? face_name : "Arial",
                                               kCFStringEncodingUTF8);
  CTFontRef base = CTFontCreateWithName(name, size, nullptr);
  CFRelease(name);
  if (height > 0) {
    // Scale so ascent + descent matches the requested cell height.
    CGFloat cell = CTFontGetAscent(base) + CTFontGetDescent(base);
    if (cell > 0) {
      CTFontRef scaled = CTFontCreateCopyWithAttributes(base, size * size / cell, nullptr, nullptr);
      CFRelease(base);
      base = scaled;
    }
  }
  CTFontSymbolicTraits traits = 0;
  if (weight >= FW_BOLD) traits |= kCTFontBoldTrait;
  if (italic) traits |= kCTFontItalicTrait;
  if (traits) {
    if (CTFontRef styled = CTFontCreateCopyWithSymbolicTraits(base, 0.0, nullptr, traits, traits)) {
      CFRelease(base);
      base = styled;
    }
  }
  f->font = base;
  f->ascent = (int)std::ceil(CTFontGetAscent(base));
  f->descent = (int)std::ceil(CTFontGetDescent(base));
  f->leading = (int)std::ceil(CTFontGetLeading(base));
  f->height = f->ascent + f->descent;
  UniChar x = 'x';
  CGGlyph glyph;
  CGSize adv = {0, 0};
  if (CTFontGetGlyphsForCharacters(base, &x, &glyph, 1)) CTFontGetAdvancesForGlyphs(base, kCTFontOrientationHorizontal, &glyph, &adv, 1);
  f->ave_width = (int)std::lround(adv.width);
  f->max_width = (int)std::ceil(CTFontGetBoundingBox(base).size.width);
#endif
  return (HFONT)f;
}

HBITMAP CreateDIBSection(HDC, const BITMAPINFO *info, UINT, void **bits, HANDLE, DWORD) {
  if (!info || info->bmiHeader.biBitCount != 24) {
    fprintf(stderr, "[win32shim] CreateDIBSection: only 24-bit DIBs are supported\n");
    if (bits) *bits = nullptr;
    return nullptr;
  }
  auto *b = new GdiBitmap;
  b->width = info->bmiHeader.biWidth;
  b->height = info->bmiHeader.biHeight < 0 ? -info->bmiHeader.biHeight : info->bmiHeader.biHeight;
  b->top_down = info->bmiHeader.biHeight < 0;
  b->stride = ((b->width * 3) + 3) & ~3;
  b->bits.assign((size_t)b->stride * b->height, 0);
  if (bits) *bits = b->bits.data();
  return (HBITMAP)b;
}

HGDIOBJ SelectObject(HDC h, HGDIOBJ object) {
  GdiDC *dc = as_dc(h);
  if (!dc || !object) return nullptr;
  uint32_t magic = *static_cast<uint32_t *>(object);
  if (magic == kFontMagic) {
    HGDIOBJ old = dc->font;
    dc->font = static_cast<GdiFont *>(object);
    return old ? old : object;
  }
  if (magic == kBitmapMagic) {
    HGDIOBJ old = dc->bitmap;
    dc->bitmap = static_cast<GdiBitmap *>(object);
    return old ? old : object;
  }
  return nullptr;
}

BOOL DeleteObject(HGDIOBJ object) {
  if (!object) return FALSE;
  uint32_t magic = *static_cast<uint32_t *>(object);
  if (magic == kFontMagic) {
    auto *f = static_cast<GdiFont *>(object);
#ifdef __APPLE__
    if (f->font) CFRelease(f->font);
#endif
    f->magic = 0;
    delete f;
    return TRUE;
  }
  if (magic == kBitmapMagic) {
    auto *b = static_cast<GdiBitmap *>(object);
    b->magic = 0;
    delete b;
    return TRUE;
  }
  return FALSE;
}

COLORREF SetBkColor(HDC h, COLORREF color) {
  GdiDC *dc = as_dc(h);
  if (!dc) return 0;
  COLORREF old = dc->bk;
  dc->bk = color;
  return old;
}

COLORREF SetTextColor(HDC h, COLORREF color) {
  GdiDC *dc = as_dc(h);
  if (!dc) return 0;
  COLORREF old = dc->text;
  dc->text = color;
  return old;
}

int SetBkMode(HDC h, int mode) {
  GdiDC *dc = as_dc(h);
  if (!dc) return 0;
  int old = dc->bk_mode;
  dc->bk_mode = mode;
  return old;
}

BOOL GetTextMetricsA(HDC h, LPTEXTMETRICA tm) {
  GdiDC *dc = as_dc(h);
  if (!dc || !dc->font || !tm) return FALSE;
  memset(tm, 0, sizeof(*tm));
  tm->tmHeight = dc->font->height;
  tm->tmAscent = dc->font->ascent;
  tm->tmDescent = dc->font->descent;
  tm->tmExternalLeading = dc->font->leading;
  tm->tmAveCharWidth = dc->font->ave_width;
  tm->tmMaxCharWidth = dc->font->max_width;
  tm->tmWeight = dc->font->weight;
  tm->tmDigitizedAspectX = tm->tmDigitizedAspectY = 96;
  tm->tmFirstChar = 0x20;
  tm->tmLastChar = 0xFF;
  tm->tmDefaultChar = '?';
  tm->tmBreakChar = ' ';
  tm->tmPitchAndFamily = VARIABLE_PITCH;
  return TRUE;
}

BOOL GetTextExtentPoint32W(HDC h, LPCWSTR text, int count, LPSIZE size) {
  GdiDC *dc = as_dc(h);
  if (!dc || !dc->font || !size) return FALSE;
  size->cx = 0;
  size->cy = dc->font->height;
#ifdef __APPLE__
  if (text && count > 0) {
    CTLineRef line = make_line(dc->font, text, count);
    double width = CTLineGetTypographicBounds(line, nullptr, nullptr, nullptr);
    CFRelease(line);
    size->cx = (LONG)std::ceil(width);
  }
#endif
  return TRUE;
}

BOOL ExtTextOutW(HDC h, int x, int y, UINT options, const RECT *rect, LPCWSTR text, UINT count, const INT *) {
  GdiDC *dc = as_dc(h);
  if (!dc || !dc->bitmap) return FALSE;
  GdiBitmap *bmp = dc->bitmap;
  if ((options & ETO_OPAQUE) && rect) fill_rect(bmp, *rect, dc->bk);
  if (!text || count == 0 || !dc->font) return TRUE;
#ifdef __APPLE__
  // Rasterize the coverage into an 8-bit gray buffer, then blend text color over the DIB.
  const int w = bmp->width, hgt = bmp->height;
  std::vector<uint8_t> coverage((size_t)w * hgt, 0);
  CGColorSpaceRef gray = CGColorSpaceCreateDeviceGray();
  CGContextRef ctx = CGBitmapContextCreate(coverage.data(), (size_t)w, (size_t)hgt, 8, (size_t)w, gray,
                                           (CGBitmapInfo)kCGImageAlphaNone);
  CGColorSpaceRelease(gray);
  if (!ctx) return FALSE;
  CGContextSetShouldAntialias(ctx, dc->font->antialias);
  CGContextSetAllowsFontSmoothing(ctx, false);
  CGContextSetShouldSmoothFonts(ctx, false);
  CGContextSetGrayFillColor(ctx, 1.0, 1.0);
  if (options & ETO_CLIPPED && rect)
    CGContextClipToRect(ctx, CGRectMake(rect->left, hgt - rect->bottom, rect->right - rect->left, rect->bottom - rect->top));
  // GDI's default alignment is TA_TOP|TA_LEFT: (x, y) is the top-left of the text cell.
  CGContextSetTextPosition(ctx, (CGFloat)x, (CGFloat)(hgt - y - dc->font->ascent));
  CTLineRef line = make_line(dc->font, text, (int)count);
  CTLineDraw(line, ctx);
  CFRelease(line);
  CGContextRelease(ctx);

  const int tr = GetRValue(dc->text), tg = GetGValue(dc->text), tb = GetBValue(dc->text);
  for (int row = 0; row < hgt; ++row) {
    // The CG buffer's first row is the top of the image.
    const uint8_t *cov = coverage.data() + (size_t)row * w;
    int dst_row = bmp->top_down ? row : (hgt - 1 - row);
    uint8_t *p = bmp->bits.data() + (size_t)dst_row * bmp->stride;
    for (int col = 0; col < w; ++col, p += 3) {
      int a = cov[col];
      if (!a) continue;
      p[0] = (uint8_t)((p[0] * (255 - a) + tb * a) / 255);
      p[1] = (uint8_t)((p[1] * (255 - a) + tg * a) / 255);
      p[2] = (uint8_t)((p[2] * (255 - a) + tr * a) / 255);
    }
  }
#endif
  return TRUE;
}

BOOL GdiFlush(void) { return TRUE; }

int GetDeviceCaps(HDC, int index) {
  switch (index) {
  case LOGPIXELSX:
  case LOGPIXELSY:
    return 96; // keep the game's point sizes as on Windows
  default:
    return 0;
  }
}

BOOL SetDeviceGammaRamp(HDC, LPVOID ramp) {
  // Forwarded to the platform layer when it supports it (see rebel_window.h).
  extern BOOL Rebel_Set_Gamma_Ramp_Internal(const void *ramp);
  return Rebel_Set_Gamma_Ramp_Internal(ramp);
}

BOOL GetDeviceGammaRamp(HDC, LPVOID ramp) {
  if (!ramp) return FALSE;
  WORD *r = static_cast<WORD *>(ramp);
  for (int c = 0; c < 3; ++c)
    for (int i = 0; i < 256; ++i) r[c * 256 + i] = (WORD)(i * 257);
  return TRUE;
}

int AddFontResourceA(LPCSTR filename) {
#ifdef __APPLE__
  if (!filename) return 0;
  std::string path = filename;
  for (char &c : path)
    if (c == '\\') c = '/';
  CFStringRef str = CFStringCreateWithCString(kCFAllocatorDefault, path.c_str(), kCFStringEncodingUTF8);
  CFURLRef url = CFURLCreateWithFileSystemPath(kCFAllocatorDefault, str, kCFURLPOSIXPathStyle, false);
  CFRelease(str);
  CFErrorRef error = nullptr;
  bool ok = CTFontManagerRegisterFontsForURL(url, kCTFontManagerScopeProcess, &error);
  CFRelease(url);
  if (error) CFRelease(error);
  if (!ok) fprintf(stderr, "[win32shim] AddFontResource(%s) failed\n", filename);
  return ok ? 1 : 0;
#else
  return 0;
#endif
}

BOOL RemoveFontResourceA(LPCSTR filename) {
#ifdef __APPLE__
  if (!filename) return FALSE;
  std::string path = filename;
  for (char &c : path)
    if (c == '\\') c = '/';
  CFStringRef str = CFStringCreateWithCString(kCFAllocatorDefault, path.c_str(), kCFStringEncodingUTF8);
  CFURLRef url = CFURLCreateWithFileSystemPath(kCFAllocatorDefault, str, kCFURLPOSIXPathStyle, false);
  CFRelease(str);
  bool ok = CTFontManagerUnregisterFontsForURL(url, kCTFontManagerScopeProcess, nullptr);
  CFRelease(url);
  return ok ? TRUE : FALSE;
#else
  return FALSE;
#endif
}

} // extern "C"
