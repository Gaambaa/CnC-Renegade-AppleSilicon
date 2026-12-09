/*
** Command & Conquer Renegade(tm) - non-Windows port.
** Licensed under the GNU GPL v3, same as the rest of the code base.
**
** The handful of D3DX 9 helpers the engine calls (Microsoft's D3DX is Windows-only):
**   D3DXGetFVFVertexSize, D3DXCreateTexture, D3DXLoadSurfaceFromSurface,
**   D3DXFilterTexture, D3DXCreateTextureFromFileExA.
** Everything goes through the IDirect3D*9 interfaces, so this works with any d3d9
** implementation (DXVK native here). Pixel conversion runs on the CPU through 32-bit ARGB.
*/
#include <d3d9.h>
#include <d3dx9.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

namespace {

/* ---------------------------------------------------------------- pixel formats */
bool Is_DXT(D3DFORMAT f) {
  return f == D3DFMT_DXT1 || f == D3DFMT_DXT2 || f == D3DFMT_DXT3 || f == D3DFMT_DXT4 || f == D3DFMT_DXT5;
}

int Bytes_Per_Pixel(D3DFORMAT f) {
  switch (f) {
  case D3DFMT_A8R8G8B8:
  case D3DFMT_X8R8G8B8:
  case D3DFMT_A8B8G8R8:
  case D3DFMT_X8B8G8R8: return 4;
  case D3DFMT_R8G8B8: return 3;
  case D3DFMT_R5G6B5:
  case D3DFMT_X1R5G5B5:
  case D3DFMT_A1R5G5B5:
  case D3DFMT_A4R4G4B4:
  case D3DFMT_X4R4G4B4:
  case D3DFMT_A8L8:
  case D3DFMT_A8R3G3B2: return 2;
  case D3DFMT_A8:
  case D3DFMT_L8:
  case D3DFMT_P8:
  case D3DFMT_A4L4:
  case D3DFMT_R3G3B2: return 1;
  default: return 0;
  }
}

inline uint32_t Expand(uint32_t v, int bits) {
  // Replicate the high bits so full scale maps to 255.
  switch (bits) {
  case 1: return v ? 255 : 0;
  case 2: return v * 85;
  case 3: return (v << 5) | (v << 2) | (v >> 1);
  case 4: return v * 17;
  case 5: return (v << 3) | (v >> 2);
  case 6: return (v << 2) | (v >> 4);
  default: return v;
  }
}

inline uint32_t ARGB(uint32_t a, uint32_t r, uint32_t g, uint32_t b) { return (a << 24) | (r << 16) | (g << 8) | b; }

bool Read_Pixel(D3DFORMAT f, const uint8_t *p, uint32_t &out) {
  uint32_t v;
  switch (f) {
  case D3DFMT_A8R8G8B8: std::memcpy(&out, p, 4); return true;
  case D3DFMT_X8R8G8B8: std::memcpy(&v, p, 4); out = v | 0xFF000000u; return true;
  case D3DFMT_A8B8G8R8:
    std::memcpy(&v, p, 4);
    out = (v & 0xFF00FF00u) | ((v & 0xFF) << 16) | ((v >> 16) & 0xFF);
    return true;
  case D3DFMT_X8B8G8R8:
    std::memcpy(&v, p, 4);
    out = 0xFF000000u | (v & 0x0000FF00u) | ((v & 0xFF) << 16) | ((v >> 16) & 0xFF);
    return true;
  case D3DFMT_R8G8B8: out = ARGB(255, p[2], p[1], p[0]); return true;
  case D3DFMT_R5G6B5:
    v = p[0] | (p[1] << 8);
    out = ARGB(255, Expand(v >> 11, 5), Expand((v >> 5) & 63, 6), Expand(v & 31, 5));
    return true;
  case D3DFMT_X1R5G5B5:
  case D3DFMT_A1R5G5B5:
    v = p[0] | (p[1] << 8);
    out = ARGB(f == D3DFMT_A1R5G5B5 ? Expand(v >> 15, 1) : 255, Expand((v >> 10) & 31, 5), Expand((v >> 5) & 31, 5),
               Expand(v & 31, 5));
    return true;
  case D3DFMT_A4R4G4B4:
  case D3DFMT_X4R4G4B4:
    v = p[0] | (p[1] << 8);
    out = ARGB(f == D3DFMT_A4R4G4B4 ? Expand(v >> 12, 4) : 255, Expand((v >> 8) & 15, 4), Expand((v >> 4) & 15, 4),
               Expand(v & 15, 4));
    return true;
  case D3DFMT_A8R3G3B2:
    v = p[0] | (p[1] << 8);
    out = ARGB(v >> 8, Expand((v >> 5) & 7, 3), Expand((v >> 2) & 7, 3), Expand(v & 3, 2));
    return true;
  case D3DFMT_R3G3B2: out = ARGB(255, Expand(p[0] >> 5, 3), Expand((p[0] >> 2) & 7, 3), Expand(p[0] & 3, 2)); return true;
  case D3DFMT_A8: out = ARGB(p[0], 0, 0, 0); return true;
  case D3DFMT_L8: out = ARGB(255, p[0], p[0], p[0]); return true;
  case D3DFMT_A8L8: out = ARGB(p[1], p[0], p[0], p[0]); return true;
  case D3DFMT_A4L4: {
    uint32_t l = Expand(p[0] & 15, 4);
    out = ARGB(Expand(p[0] >> 4, 4), l, l, l);
    return true;
  }
  default: return false;
  }
}

bool Write_Pixel(D3DFORMAT f, uint8_t *p, uint32_t c) {
  uint32_t a = c >> 24, r = (c >> 16) & 255, g = (c >> 8) & 255, b = c & 255;
  uint32_t v;
  switch (f) {
  case D3DFMT_A8R8G8B8:
  case D3DFMT_X8R8G8B8: std::memcpy(p, &c, 4); return true;
  case D3DFMT_A8B8G8R8:
  case D3DFMT_X8B8G8R8:
    v = (c & 0xFF00FF00u) | (r) | (b << 16);
    std::memcpy(p, &v, 4);
    return true;
  case D3DFMT_R8G8B8:
    p[0] = (uint8_t)b;
    p[1] = (uint8_t)g;
    p[2] = (uint8_t)r;
    return true;
  case D3DFMT_R5G6B5: v = ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3); break;
  case D3DFMT_X1R5G5B5:
  case D3DFMT_A1R5G5B5: v = ((a >= 128 ? 1u : 0u) << 15) | ((r >> 3) << 10) | ((g >> 3) << 5) | (b >> 3); break;
  case D3DFMT_A4R4G4B4:
  case D3DFMT_X4R4G4B4: v = ((a >> 4) << 12) | ((r >> 4) << 8) | ((g >> 4) << 4) | (b >> 4); break;
  case D3DFMT_A8R3G3B2: v = (a << 8) | ((r >> 5) << 5) | ((g >> 5) << 2) | (b >> 6); break;
  case D3DFMT_R3G3B2: p[0] = (uint8_t)(((r >> 5) << 5) | ((g >> 5) << 2) | (b >> 6)); return true;
  case D3DFMT_A8: p[0] = (uint8_t)a; return true;
  case D3DFMT_L8: p[0] = (uint8_t)((r * 77 + g * 150 + b * 29) >> 8); return true;
  case D3DFMT_A8L8:
    p[0] = (uint8_t)((r * 77 + g * 150 + b * 29) >> 8);
    p[1] = (uint8_t)a;
    return true;
  case D3DFMT_A4L4: p[0] = (uint8_t)(((a >> 4) << 4) | (((r * 77 + g * 150 + b * 29) >> 8) >> 4)); return true;
  default: return false;
  }
  p[0] = (uint8_t)v;
  p[1] = (uint8_t)(v >> 8);
  return true;
}

/* ---------------------------------------------------------------- DXT decoding */
void Decode_Color_Block(const uint8_t *src, uint32_t out[16], bool dxt1) {
  uint32_t c0 = src[0] | (src[1] << 8), c1 = src[2] | (src[3] << 8);
  uint32_t pal[4];
  auto rgb = [](uint32_t c) { return ARGB(255, Expand(c >> 11, 5), Expand((c >> 5) & 63, 6), Expand(c & 31, 5)); };
  pal[0] = rgb(c0);
  pal[1] = rgb(c1);
  auto mix = [](uint32_t x, uint32_t y, int wx, int wy, int d) {
    uint32_t r = (((x >> 16) & 255) * wx + ((y >> 16) & 255) * wy) / d;
    uint32_t g = (((x >> 8) & 255) * wx + ((y >> 8) & 255) * wy) / d;
    uint32_t b = ((x & 255) * wx + (y & 255) * wy) / d;
    return ARGB(255, r, g, b);
  };
  if (c0 > c1 || !dxt1) {
    pal[2] = mix(pal[0], pal[1], 2, 1, 3);
    pal[3] = mix(pal[0], pal[1], 1, 2, 3);
  } else {
    pal[2] = mix(pal[0], pal[1], 1, 1, 2);
    pal[3] = 0; // transparent black
  }
  uint32_t bits = src[4] | (src[5] << 8) | (src[6] << 16) | ((uint32_t)src[7] << 24);
  for (int i = 0; i < 16; ++i) out[i] = pal[(bits >> (2 * i)) & 3];
}

void Decode_DXT_Block(D3DFORMAT f, const uint8_t *src, uint32_t out[16]) {
  if (f == D3DFMT_DXT1) {
    Decode_Color_Block(src, out, true);
    return;
  }
  Decode_Color_Block(src + 8, out, false);
  if (f == D3DFMT_DXT2 || f == D3DFMT_DXT3) {
    for (int i = 0; i < 16; ++i) {
      uint32_t a = (src[i / 2] >> ((i & 1) * 4)) & 15;
      out[i] = (out[i] & 0x00FFFFFFu) | (Expand(a, 4) << 24);
    }
  } else {
    uint32_t a[8];
    a[0] = src[0];
    a[1] = src[1];
    if (a[0] > a[1]) {
      for (int i = 1; i < 7; ++i) a[i + 1] = ((7 - i) * a[0] + i * a[1]) / 7;
    } else {
      for (int i = 1; i < 5; ++i) a[i + 1] = ((5 - i) * a[0] + i * a[1]) / 5;
      a[6] = 0;
      a[7] = 255;
    }
    uint64_t bits = 0;
    for (int i = 0; i < 6; ++i) bits |= (uint64_t)src[2 + i] << (8 * i);
    for (int i = 0; i < 16; ++i) out[i] = (out[i] & 0x00FFFFFFu) | (a[(bits >> (3 * i)) & 7] << 24);
  }
}

/* ---------------------------------------------------------------- surface <-> ARGB image */
struct Image {
  UINT width = 0, height = 0;
  std::vector<uint32_t> pixels;
};

RECT Full_Rect(const D3DSURFACE_DESC &d) {
  RECT r = {0, 0, (LONG)d.Width, (LONG)d.Height};
  return r;
}

// GPU-only surfaces (render targets, D3DPOOL_DEFAULT) cannot be locked. Like D3DX, go through
// a system-memory copy: GetRenderTargetData to read, UpdateSurface to write.
IDirect3DSurface9 *Make_Staging_Surface(IDirect3DSurface9 *surface, const D3DSURFACE_DESC &desc) {
  IDirect3DDevice9 *device = nullptr;
  if (FAILED(surface->GetDevice(&device)) || !device) return nullptr;
  IDirect3DSurface9 *staging = nullptr;
  HRESULT hr = device->CreateOffscreenPlainSurface(desc.Width, desc.Height, desc.Format, D3DPOOL_SYSTEMMEM, &staging,
                                                   nullptr);
  device->Release();
  return SUCCEEDED(hr) ? staging : nullptr;
}

HRESULT Read_Surface(IDirect3DSurface9 *surface, const D3DSURFACE_DESC &desc, const RECT &rect, Image &img) {
  D3DLOCKED_RECT lr;
  HRESULT hr = surface->LockRect(&lr, nullptr, D3DLOCK_READONLY);
  if (FAILED(hr) && desc.Pool == D3DPOOL_DEFAULT) {
    IDirect3DSurface9 *staging = Make_Staging_Surface(surface, desc);
    if (!staging) return hr;
    IDirect3DDevice9 *device = nullptr;
    surface->GetDevice(&device);
    hr = (desc.Usage & D3DUSAGE_RENDERTARGET) ? device->GetRenderTargetData(surface, staging)
                                              : device->StretchRect(surface, nullptr, staging, nullptr, D3DTEXF_NONE);
    device->Release();
    if (SUCCEEDED(hr)) {
      D3DSURFACE_DESC staging_desc;
      staging->GetDesc(&staging_desc);
      hr = Read_Surface(staging, staging_desc, rect, img);
    }
    staging->Release();
    return hr;
  }
  if (FAILED(hr)) return hr;
  img.width = (UINT)(rect.right - rect.left);
  img.height = (UINT)(rect.bottom - rect.top);
  img.pixels.assign((size_t)img.width * img.height, 0);
  const uint8_t *base = static_cast<const uint8_t *>(lr.pBits);
  hr = D3D_OK;
  if (Is_DXT(desc.Format)) {
    const int block_bytes = desc.Format == D3DFMT_DXT1 ? 8 : 16;
    uint32_t block[16];
    for (UINT y = 0; y < img.height; ++y) {
      UINT sy = (UINT)rect.top + y;
      for (UINT x = 0; x < img.width; ++x) {
        UINT sx = (UINT)rect.left + x;
        // Decode the whole block when entering it (or at the first pixel of each row inside it).
        if (x == 0 || (sx & 3) == 0) {
          const uint8_t *b = base + (size_t)(sy / 4) * lr.Pitch + (size_t)(sx / 4) * block_bytes;
          Decode_DXT_Block(desc.Format, b, block);
        }
        img.pixels[(size_t)y * img.width + x] = block[(sy & 3) * 4 + (sx & 3)];
      }
    }
  } else {
    int bpp = Bytes_Per_Pixel(desc.Format);
    if (!bpp) {
      hr = D3DERR_INVALIDCALL;
    } else {
      for (UINT y = 0; y < img.height && hr == D3D_OK; ++y) {
        const uint8_t *row = base + (size_t)(rect.top + y) * lr.Pitch + (size_t)rect.left * bpp;
        for (UINT x = 0; x < img.width; ++x) {
          if (!Read_Pixel(desc.Format, row + (size_t)x * bpp, img.pixels[(size_t)y * img.width + x])) {
            hr = D3DERR_INVALIDCALL;
            break;
          }
        }
      }
    }
  }
  surface->UnlockRect();
  return hr;
}

// Resample src into a dst_w x dst_h image. Point sampling for NONE/POINT, otherwise a box
// filter over the covered source area (exact for the 2:1 mipmap case).
void Resample(const Image &src, UINT dst_w, UINT dst_h, DWORD filter, Image &dst) {
  dst.width = dst_w;
  dst.height = dst_h;
  dst.pixels.assign((size_t)dst_w * dst_h, 0);
  if (!src.width || !src.height) return;
  DWORD kind = filter & 0xFF;
  bool point = kind == D3DX_FILTER_NONE || kind == D3DX_FILTER_POINT || (src.width == dst_w && src.height == dst_h);
  for (UINT y = 0; y < dst_h; ++y) {
    for (UINT x = 0; x < dst_w; ++x) {
      if (point) {
        UINT sx = kind == D3DX_FILTER_NONE ? x : (UINT)((uint64_t)x * src.width / dst_w);
        UINT sy = kind == D3DX_FILTER_NONE ? y : (UINT)((uint64_t)y * src.height / dst_h);
        dst.pixels[(size_t)y * dst_w + x] =
            (sx < src.width && sy < src.height) ? src.pixels[(size_t)sy * src.width + sx] : 0;
        continue;
      }
      UINT x0 = (UINT)((uint64_t)x * src.width / dst_w), x1 = (UINT)((uint64_t)(x + 1) * src.width / dst_w);
      UINT y0 = (UINT)((uint64_t)y * src.height / dst_h), y1 = (UINT)((uint64_t)(y + 1) * src.height / dst_h);
      x1 = std::max(x1, x0 + 1);
      y1 = std::max(y1, y0 + 1);
      uint64_t sum[4] = {0, 0, 0, 0};
      uint32_t n = 0;
      for (UINT sy = y0; sy < y1 && sy < src.height; ++sy) {
        for (UINT sx = x0; sx < x1 && sx < src.width; ++sx) {
          uint32_t c = src.pixels[(size_t)sy * src.width + sx];
          sum[0] += c >> 24;
          sum[1] += (c >> 16) & 255;
          sum[2] += (c >> 8) & 255;
          sum[3] += c & 255;
          ++n;
        }
      }
      if (n) {
        dst.pixels[(size_t)y * dst_w + x] = ARGB((uint32_t)((sum[0] + n / 2) / n), (uint32_t)((sum[1] + n / 2) / n),
                                                 (uint32_t)((sum[2] + n / 2) / n), (uint32_t)((sum[3] + n / 2) / n));
      }
    }
  }
}

HRESULT Write_Surface(IDirect3DSurface9 *surface, const D3DSURFACE_DESC &desc, const RECT &rect, const Image &img) {
  int bpp = Bytes_Per_Pixel(desc.Format);
  if (!bpp) return D3DERR_INVALIDCALL;
  D3DLOCKED_RECT lr;
  HRESULT hr = surface->LockRect(&lr, nullptr, 0);
  if (FAILED(hr) && desc.Pool == D3DPOOL_DEFAULT) {
    IDirect3DSurface9 *staging = Make_Staging_Surface(surface, desc);
    if (!staging) return hr;
    D3DSURFACE_DESC staging_desc;
    staging->GetDesc(&staging_desc);
    hr = Write_Surface(staging, staging_desc, rect, img);
    if (SUCCEEDED(hr)) {
      IDirect3DDevice9 *device = nullptr;
      surface->GetDevice(&device);
      POINT at = {rect.left, rect.top};
      hr = device->UpdateSurface(staging, &rect, surface, &at);
      device->Release();
    }
    staging->Release();
    return hr;
  }
  if (FAILED(hr)) return hr;
  uint8_t *base = static_cast<uint8_t *>(lr.pBits);
  hr = D3D_OK;
  for (UINT y = 0; y < img.height && hr == D3D_OK; ++y) {
    uint8_t *row = base + (size_t)(rect.top + y) * lr.Pitch + (size_t)rect.left * bpp;
    for (UINT x = 0; x < img.width; ++x) {
      if (!Write_Pixel(desc.Format, row + (size_t)x * bpp, img.pixels[(size_t)y * img.width + x])) {
        hr = D3DERR_INVALIDCALL;
        break;
      }
    }
  }
  surface->UnlockRect();
  return hr;
}

// Same compressed format and same size: copy whole 4x4 blocks.
HRESULT Copy_DXT_Blocks(IDirect3DSurface9 *dst, const RECT &dr, IDirect3DSurface9 *src, const RECT &sr,
                        D3DFORMAT format) {
  const int block_bytes = format == D3DFMT_DXT1 ? 8 : 16;
  if ((dr.left | dr.top | sr.left | sr.top) & 3) return D3DERR_INVALIDCALL;
  D3DLOCKED_RECT sl, dl;
  HRESULT hr = src->LockRect(&sl, nullptr, D3DLOCK_READONLY);
  if (FAILED(hr)) return hr;
  hr = dst->LockRect(&dl, nullptr, 0);
  if (FAILED(hr)) {
    src->UnlockRect();
    return hr;
  }
  UINT bw = (UINT)(sr.right - sr.left + 3) / 4, bh = (UINT)(sr.bottom - sr.top + 3) / 4;
  for (UINT by = 0; by < bh; ++by) {
    const uint8_t *s = static_cast<const uint8_t *>(sl.pBits) + (size_t)(sr.top / 4 + by) * sl.Pitch +
                       (size_t)(sr.left / 4) * block_bytes;
    uint8_t *d = static_cast<uint8_t *>(dl.pBits) + (size_t)(dr.top / 4 + by) * dl.Pitch +
                 (size_t)(dr.left / 4) * block_bytes;
    std::memcpy(d, s, (size_t)bw * block_bytes);
  }
  dst->UnlockRect();
  src->UnlockRect();
  return D3D_OK;
}

} // namespace

/* ================================================================ exported API */

UINT WINAPI D3DXGetFVFVertexSize(DWORD fvf) {
  UINT size = 0;
  switch (fvf & D3DFVF_POSITION_MASK) {
  case D3DFVF_XYZ: size = 12; break;
  case D3DFVF_XYZRHW: size = 16; break;
  case D3DFVF_XYZB1: size = 16; break;
  case D3DFVF_XYZB2: size = 20; break;
  case D3DFVF_XYZB3: size = 24; break;
  case D3DFVF_XYZB4: size = 28; break;
  case D3DFVF_XYZB5: size = 32; break;
  case D3DFVF_XYZW: size = 16; break;
  default: break;
  }
  if (fvf & D3DFVF_NORMAL) size += 12;
  if (fvf & D3DFVF_PSIZE) size += 4;
  if (fvf & D3DFVF_DIFFUSE) size += 4;
  if (fvf & D3DFVF_SPECULAR) size += 4;
  UINT tex_count = (fvf & D3DFVF_TEXCOUNT_MASK) >> D3DFVF_TEXCOUNT_SHIFT;
  for (UINT i = 0; i < tex_count; ++i) {
    switch ((fvf >> (16 + i * 2)) & 3) {
    case D3DFVF_TEXTUREFORMAT1: size += 4; break;
    case D3DFVF_TEXTUREFORMAT2: size += 8; break;
    case D3DFVF_TEXTUREFORMAT3: size += 12; break;
    case D3DFVF_TEXTUREFORMAT4: size += 16; break;
    }
  }
  return size;
}

HRESULT WINAPI D3DXCreateTexture(IDirect3DDevice9 *device, UINT width, UINT height, UINT miplevels, DWORD usage,
                                 D3DFORMAT format, D3DPOOL pool, IDirect3DTexture9 **texture) {
  if (!device || !texture) return D3DERR_INVALIDCALL;
  *texture = nullptr;
  if (width == D3DX_DEFAULT || width == 0) width = 256;
  if (height == D3DX_DEFAULT || height == 0) height = 256;
  if (miplevels == D3DX_DEFAULT) miplevels = 0; // full chain
  if (format == D3DFMT_UNKNOWN || format == (D3DFORMAT)D3DX_DEFAULT) format = D3DFMT_A8R8G8B8;
  if (Is_DXT(format)) {
    width = (width + 3) & ~3u;
    height = (height + 3) & ~3u;
  }
  HRESULT hr = device->CreateTexture(width, height, miplevels, usage, format, pool, texture, nullptr);
  if (SUCCEEDED(hr)) return hr;

  // D3DX picks the closest supported format when the requested one is not available.
  static const D3DFORMAT fallbacks[] = {D3DFMT_A8R8G8B8, D3DFMT_X8R8G8B8};
  bool has_alpha = format == D3DFMT_A1R5G5B5 || format == D3DFMT_A4R4G4B4 || format == D3DFMT_A8 ||
                   format == D3DFMT_A8L8 || format == D3DFMT_A8R3G3B2 || format == D3DFMT_A4L4 ||
                   format == D3DFMT_A8B8G8R8 || format == D3DFMT_A8R8G8B8 || format == D3DFMT_DXT2 ||
                   format == D3DFMT_DXT3 || format == D3DFMT_DXT4 || format == D3DFMT_DXT5;
  for (D3DFORMAT f : fallbacks) {
    if (f == format || (!has_alpha && f == D3DFMT_A8R8G8B8 && format != D3DFMT_R8G8B8)) continue;
    hr = device->CreateTexture(width, height, miplevels, usage, f, pool, texture, nullptr);
    if (SUCCEEDED(hr)) return hr;
  }
  return device->CreateTexture(width, height, miplevels, usage, D3DFMT_A8R8G8B8, pool, texture, nullptr);
}

HRESULT WINAPI D3DXLoadSurfaceFromSurface(IDirect3DSurface9 *dst, const PALETTEENTRY *, const RECT *dst_rect,
                                          IDirect3DSurface9 *src, const PALETTEENTRY *, const RECT *src_rect,
                                          DWORD filter, D3DCOLOR color_key) {
  if (!dst || !src) return D3DERR_INVALIDCALL;
  D3DSURFACE_DESC dd, sd;
  if (FAILED(dst->GetDesc(&dd)) || FAILED(src->GetDesc(&sd))) return D3DERR_INVALIDCALL;
  RECT dr = dst_rect ? *dst_rect : Full_Rect(dd);
  RECT sr = src_rect ? *src_rect : Full_Rect(sd);
  if (dr.right <= dr.left || dr.bottom <= dr.top || sr.right <= sr.left || sr.bottom <= sr.top) return D3D_OK;
  if (filter == D3DX_DEFAULT) filter = D3DX_FILTER_TRIANGLE | D3DX_FILTER_DITHER;

  bool same_size = (dr.right - dr.left) == (sr.right - sr.left) && (dr.bottom - dr.top) == (sr.bottom - sr.top);
  if (Is_DXT(dd.Format)) {
    if (dd.Format == sd.Format && same_size && color_key == 0) return Copy_DXT_Blocks(dst, dr, src, sr, dd.Format);
    static bool warned = false;
    if (!warned) {
      warned = true;
      std::fprintf(stderr, "[d3dx] D3DXLoadSurfaceFromSurface: no DXT encoder (format %u <- %u)\n",
                   (unsigned)dd.Format, (unsigned)sd.Format);
    }
    return D3DERR_INVALIDCALL;
  }

  Image in, out;
  HRESULT hr = Read_Surface(src, sd, sr, in);
  if (FAILED(hr)) return hr;
  if (color_key) {
    for (uint32_t &c : in.pixels)
      if (c == color_key) c = 0;
  }
  Resample(in, (UINT)(dr.right - dr.left), (UINT)(dr.bottom - dr.top), filter, out);
  return Write_Surface(dst, dd, dr, out);
}

HRESULT WINAPI D3DXFilterTexture(IDirect3DBaseTexture9 *base, const PALETTEENTRY *palette, UINT src_level,
                                 DWORD filter) {
  if (!base) return D3DERR_INVALIDCALL;
  if (base->GetType() != D3DRTYPE_TEXTURE) return D3DERR_NOTAVAILABLE;
  auto *texture = static_cast<IDirect3DTexture9 *>(base);
  if (src_level == D3DX_DEFAULT) src_level = 0;
  if (filter == D3DX_DEFAULT) filter = D3DX_FILTER_BOX;
  UINT levels = texture->GetLevelCount();
  D3DSURFACE_DESC desc;
  if (FAILED(texture->GetLevelDesc(0, &desc))) return D3DERR_INVALIDCALL;
  if (Is_DXT(desc.Format)) return D3D_OK; // compressed textures ship with their mip chain
  for (UINT level = src_level + 1; level < levels; ++level) {
    IDirect3DSurface9 *upper = nullptr, *lower = nullptr;
    if (FAILED(texture->GetSurfaceLevel(level - 1, &upper))) return D3DERR_INVALIDCALL;
    if (FAILED(texture->GetSurfaceLevel(level, &lower))) {
      upper->Release();
      return D3DERR_INVALIDCALL;
    }
    HRESULT hr = D3DXLoadSurfaceFromSurface(lower, palette, nullptr, upper, palette, nullptr, filter, 0);
    lower->Release();
    upper->Release();
    if (FAILED(hr)) return hr;
  }
  return D3D_OK;
}

HRESULT WINAPI D3DXCreateTextureFromFileExA(IDirect3DDevice9 *, const char *srcfile, UINT, UINT, UINT, DWORD,
                                            D3DFORMAT, D3DPOOL, DWORD, DWORD, D3DCOLOR, D3DXIMAGE_INFO *,
                                            PALETTEENTRY *, IDirect3DTexture9 **texture) {
  // The engine loads its .dds/.tga textures itself (textureloader.cpp); this path is only a
  // fallback, and the caller shows the "missing texture" on failure.
  if (texture) *texture = nullptr;
  std::fprintf(stderr, "[d3dx] D3DXCreateTextureFromFileExA(%s): not supported\n", srcfile ? srcfile : "(null)");
  return D3DXERR_INVALIDDATA;
}
