// Native D3DX 8.1 texture/surface subset used by RP8. Supported filters:
// NONE, POINT and TRIANGLE. DDS/BMP/TGA/PPM plus SDL3_image PNG/JPEG codecs.
// Images are decoded with format-specific readers or SDL3_image, converted
// with the project's portable TexConvert (src/TexConvert/TexConvert.cpp) and
// moved through the real D3D8 COM objects (LockRect/UnlockRect,
// CreateTexture, CreateCubeTexture). Unsupported codecs/filters fail with an
// explicit HRESULT; no success is ever fabricated.

#include "linux_port/win32_compat.h"
#include "d3dx8tex.h"

#include "TexConvert.h"

#include <SDL3/SDL.h>
#include <SDL3_image/SDL_image.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <vector>

namespace {

// D3DFMT <-> TexConvert pfenum. P8 is a palette source only; mapping it to a
// D3DFMT would imply an unrelated A8 surface format and is intentionally not
// exposed.
struct FmtPair {
  D3DFORMAT d3d;
  unsigned pf;
};
const FmtPair kFmtPairs[] = {
    {D3DFMT_A8R8G8B8, TexConvert::kA8R8G8B8},
    {D3DFMT_X8R8G8B8, TexConvert::kX8R8G8B8},
    {D3DFMT_R8G8B8, TexConvert::kR8G8B8},
    {D3DFMT_R5G6B5, TexConvert::kR5G6B5},
    {D3DFMT_A1R5G5B5, TexConvert::kA1R5G5B5},
    {D3DFMT_X1R5G5B5, TexConvert::kX1R5G5B5},
    {D3DFMT_A4R4G4B4, TexConvert::kA4R4G4B4},
    {D3DFMT_DXT1, TexConvert::kDxt1},
    {D3DFMT_DXT2, TexConvert::kDxt2},
    {D3DFMT_DXT3, TexConvert::kDxt3},
    {D3DFMT_DXT4, TexConvert::kDxt4},
    {D3DFMT_DXT5, TexConvert::kDxt5},
};
const unsigned kFmtCount = sizeof(kFmtPairs) / sizeof(kFmtPairs[0]);

static unsigned pf_for_d3d(D3DFORMAT f) {
  if (f == D3DFMT_P8)
    return TexConvert::kP8; // Source indices use the caller-provided RGB palette.
  for (unsigned i = 0; i < kFmtCount; ++i)
    if (kFmtPairs[i].d3d == f)
      return kFmtPairs[i].pf;
  return 0;
}

static D3DFORMAT d3d_for_pf(unsigned pf) {
  for (unsigned i = 0; i < kFmtCount; ++i)
    if (kFmtPairs[i].pf == pf)
      return kFmtPairs[i].d3d;
  return D3DFMT_UNKNOWN;
}

// ---------------------------------------------------------------------------
// Bounded decoders. Each returns a decoded image description; anything not
// covered fails explicitly (the caller surfaces the HRESULT, never success).
// ---------------------------------------------------------------------------
struct ImageData {
  std::vector<uint8_t> bits;                  // base level for non-cube images
  std::vector<std::vector<uint8_t>> mip_bits; // non-cube mip chain (level 0 = base)
  std::vector<std::vector<std::vector<uint8_t>>> cube_mips; // cube: face x level

  unsigned w = 0;
  unsigned h = 0;
  unsigned mips = 1;
  unsigned pf = 0;
  bool cube = false;
  unsigned file_format = D3DXIFF_JPG;
  std::vector<uint8_t> palette_rgb; // P8 sources: 256 * 3 RGB triplets
};

static uint32_t rd32le(const uint8_t* p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
         ((uint32_t)p[3] << 24);
}

static uint16_t rd16le(const uint8_t* p) {
  return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static void wr32le(std::vector<uint8_t>& out, size_t off, uint32_t v) {
  if (off + 4 > out.size())
    return;
  out[off] = (uint8_t)v;
  out[off + 1] = (uint8_t)(v >> 8);
  out[off + 2] = (uint8_t)(v >> 16);
  out[off + 3] = (uint8_t)(v >> 24);
}

static void wr16le(std::vector<uint8_t>& out, size_t off, uint16_t v) {
  if (off + 2 > out.size())
    return;
  out[off] = (uint8_t)v;
  out[off + 1] = (uint8_t)(v >> 8);
}

static std::vector<uint8_t> dds_fourcc_bytes(uint32_t v) {
  return std::vector<uint8_t>{(uint8_t)v, (uint8_t)(v >> 8), (uint8_t)(v >> 16),
                              (uint8_t)(v >> 24)};
}

static uint32_t fourcc_from_ascii(const char* s) {
  return (uint32_t)((uint8_t)s[0]) | ((uint32_t)((uint8_t)s[1]) << 8) |
         ((uint32_t)((uint8_t)s[2]) << 16) | ((uint32_t)((uint8_t)s[3]) << 24);
}

static unsigned dds_mip_count(unsigned w, unsigned h) {
  unsigned levels = 0;
  unsigned mw = w, mh = h;
  while (mw || mh) {
    ++levels;
    mw /= 2;
    mh /= 2;
  }
  return levels == 0 ? 1 : levels;
}

static bool safe_uint64_mul(uint64_t a, uint64_t b, uint64_t* out) {
  if (a == 0 || b == 0) {
    *out = 0;
    return true;
  }
  if (a > std::numeric_limits<uint64_t>::max() / b)
    return false;
  *out = a * b;
  return true;
}

static bool safe_uint64_add(uint64_t a, uint64_t b, uint64_t* out) {
  if (b > std::numeric_limits<uint64_t>::max() - a)
    return false;
  *out = a + b;
  return true;
}

// Standard DDS format mapping. Returns TexConvert pf, block size if compressed.
struct DdsFormat {
  bool ok = false;
  unsigned pf = 0;
  bool compressed = false;
  unsigned bytes_per_pixel = 0;
  unsigned block_bytes = 0;
  uint32_t ddspf_flags = 0;
  uint32_t fourcc = 0;
  uint32_t bits = 0;
  uint32_t r_mask = 0;
  uint32_t g_mask = 0;
  uint32_t b_mask = 0;
  uint32_t a_mask = 0;
};

static DdsFormat map_dds_format(uint32_t flags, uint32_t fourcc, uint32_t bits,
                                uint32_t r_mask, uint32_t g_mask, uint32_t b_mask,
                                uint32_t a_mask) {
  DdsFormat out{};
  const uint32_t DDPF_FOURCC = 0x4u;
  const uint32_t DDPF_RGB = 0x40u;
  const uint32_t DDPF_ALPHAPIXELS = 0x1u;

  if (flags & DDPF_FOURCC) {
    const std::vector<uint8_t> cc = dds_fourcc_bytes(fourcc);
    if (cc == std::vector<uint8_t>{'D','X','T','1'}) {
      out.pf = TexConvert::kDxt1;
      out.compressed = true;
      out.block_bytes = 8;
    } else if (cc == std::vector<uint8_t>{'D','X','T','2'}) {
      out.pf = TexConvert::kDxt2;
      out.compressed = true;
      out.block_bytes = 16;
    } else if (cc == std::vector<uint8_t>{'D','X','T','3'}) {
      out.pf = TexConvert::kDxt3;
      out.compressed = true;
      out.block_bytes = 16;
    } else if (cc == std::vector<uint8_t>{'D','X','T','4'}) {
      out.pf = TexConvert::kDxt4;
      out.compressed = true;
      out.block_bytes = 16;
    } else if (cc == std::vector<uint8_t>{'D','X','T','5'}) {
      out.pf = TexConvert::kDxt5;
      out.compressed = true;
      out.block_bytes = 16;
    } else {
      return out;
    }
    out.ddspf_flags = flags;
    out.fourcc = fourcc;
    out.ok = true;
    return out;
  }

  if ((flags & DDPF_RGB) == 0)
    return out;

  const uint32_t A8R8G8B8_R = 0x00ff0000u;
  const uint32_t A8R8G8B8_G = 0x0000ff00u;
  const uint32_t A8R8G8B8_B = 0x000000ffu;
  const uint32_t A8R8G8B8_A = 0xff000000u;

  const uint32_t A4R4G4B4_R = 0x00000f00u;
  const uint32_t A4R4G4B4_G = 0x000000f0u;
  const uint32_t A4R4G4B4_B = 0x0000000fu;
  const uint32_t A4R4G4B4_A = 0x0000f000u;

  const uint32_t A1R5G5B5_R = 0x00007c00u;
  const uint32_t A1R5G5B5_G = 0x000003e0u;
  const uint32_t A1R5G5B5_B = 0x0000001fu;
  const uint32_t A1R5G5B5_A = 0x00008000u;

  const uint32_t R5G6B5_R = 0x0000f800u;
  const uint32_t R5G6B5_G = 0x000007e0u;
  const uint32_t R5G6B5_B = 0x0000001fu;

  if (bits == 32 && (flags & DDPF_ALPHAPIXELS) && r_mask == A8R8G8B8_R &&
      g_mask == A8R8G8B8_G && b_mask == A8R8G8B8_B && a_mask == A8R8G8B8_A) {
    out.pf = TexConvert::kA8R8G8B8;
    out.bytes_per_pixel = 4;
  } else if (bits == 32 && !(flags & DDPF_ALPHAPIXELS) && r_mask == A8R8G8B8_R &&
             g_mask == A8R8G8B8_G && b_mask == A8R8G8B8_B && a_mask == 0) {
    out.pf = TexConvert::kX8R8G8B8;
    out.bytes_per_pixel = 4;
  } else if (bits == 24 && !(flags & DDPF_ALPHAPIXELS) && r_mask == A8R8G8B8_R &&
             g_mask == A8R8G8B8_G && b_mask == A8R8G8B8_B && a_mask == 0) {
    out.pf = TexConvert::kR8G8B8;
    out.bytes_per_pixel = 3;
  } else if (bits == 16 && (flags & DDPF_ALPHAPIXELS) && r_mask == A4R4G4B4_R &&
             g_mask == A4R4G4B4_G && b_mask == A4R4G4B4_B && a_mask == A4R4G4B4_A) {
    out.pf = TexConvert::kA4R4G4B4;
    out.bytes_per_pixel = 2;
  } else if (bits == 16 && (flags & DDPF_ALPHAPIXELS) && r_mask == A1R5G5B5_R &&
             g_mask == A1R5G5B5_G && b_mask == A1R5G5B5_B && a_mask == A1R5G5B5_A) {
    out.pf = TexConvert::kA1R5G5B5;
    out.bytes_per_pixel = 2;
  } else if (bits == 16 && !(flags & DDPF_ALPHAPIXELS) && r_mask == R5G6B5_R &&
             g_mask == R5G6B5_G && b_mask == R5G6B5_B && a_mask == 0) {
    out.pf = TexConvert::kR5G6B5;
    out.bytes_per_pixel = 2;
  } else {
    return out;
  }

  out.ok = true;
  out.ddspf_flags = flags;
  out.fourcc = fourcc;
  out.bits = bits;
  out.r_mask = r_mask;
  out.g_mask = g_mask;
  out.b_mask = b_mask;
  out.a_mask = a_mask;
  return out;
}

static bool decode_dds(const uint8_t* d, size_t n, ImageData& out) {
  if (n < 128 || d[0] != 'D' || d[1] != 'D' || d[2] != 'S' || d[3] != ' ')
    return false;
  if (rd32le(d + 4) != 124)
    return false;
  if (rd32le(d + 76) != 32)
    return false;

  const uint32_t height = rd32le(d + 12);
  const uint32_t width = rd32le(d + 16);
  const uint32_t depth = rd32le(d + 24);
  unsigned mips = rd32le(d + 28);
  const uint32_t caps = rd32le(d + 108);
  const uint32_t caps2 = rd32le(d + 112);
  (void)caps;

  // Some 2D DDS writers store a unit depth without DDSD_DEPTH (HD HUD assets).
  // Accept that spelling while keeping volume textures outside this 2D reader.
  if (width == 0 || height == 0 || depth > 1 || (caps2 & 0x00200000u) != 0 ||
      width > 0x8000u || height > 0x8000u)
    return false;
  const bool cube = (caps2 & 0x00000200u) != 0;
  if (cube && (caps2 & 0x0000fc00u) != 0x0000fc00u)
    return false;

  if (mips == 0)
    mips = 1;
  const unsigned max_mips = dds_mip_count(width, height);
  if (mips == 0 || mips > max_mips)
    return false;

  const DdsFormat fmt = map_dds_format(rd32le(d + 80), rd32le(d + 84), rd32le(d + 88),
                                       rd32le(d + 92), rd32le(d + 96),
                                       rd32le(d + 100), rd32le(d + 104));
  if (!fmt.ok)
    return false;

  uint64_t face_bytes = 0;
  std::vector<uint64_t> level_offsets(mips), level_sizes(mips);
  const uint64_t available = (uint64_t)n - 128;
  for (unsigned level = 0; level < mips; ++level) {
    const unsigned mw = level == 0 ? width : (width >> level);
    const unsigned mh = level == 0 ? height : (height >> level);
    const unsigned w1 = mw ? mw : 1u;
    const unsigned h1 = mh ? mh : 1u;
    uint64_t bytes = 0;
    if (fmt.compressed) {
      uint64_t blocks = 0;
      if (!safe_uint64_mul((w1 + 3u) / 4u, (h1 + 3u) / 4u, &blocks))
        return false;
      if (!safe_uint64_mul(blocks, fmt.block_bytes, &bytes))
        return false;
    } else {
      uint64_t pixels = 0;
      if (!safe_uint64_mul(w1, h1, &pixels) ||
          !safe_uint64_mul(pixels, fmt.bytes_per_pixel, &bytes))
        return false;
    }
    if (bytes > available - face_bytes)
      return false;
    level_offsets[level] = face_bytes;
    level_sizes[level] = bytes;
    if (!safe_uint64_add(face_bytes, bytes, &face_bytes))
      return false;
  }

  const uint64_t faces = cube ? 6 : 1;
  uint64_t total = 0;
  if (!safe_uint64_mul(face_bytes, faces, &total))
    return false;
  if (total != available)
    return false;

  out.w = width;
  out.h = height;
  out.mips = mips;
  out.pf = fmt.pf;
  out.cube = cube;
  out.file_format = D3DXIFF_DDS;

  if (cube) {
    out.cube_mips.resize(6);
    for (unsigned face = 0; face < 6; ++face) {
      out.cube_mips[face].resize(mips);
      for (unsigned level = 0; level < mips; ++level) {
        const size_t off = 128 + (size_t)face * (size_t)face_bytes + (size_t)level_offsets[level];
        out.cube_mips[face][level].assign(d + off, d + off + (size_t)level_sizes[level]);
      }
    }
  } else {
    out.mip_bits.resize(mips);
    for (unsigned level = 0; level < mips; ++level) {
      const size_t off = 128 + (size_t)level_offsets[level];
      out.mip_bits[level].assign(d + off, d + off + (size_t)level_sizes[level]);
    }
    out.bits = out.mip_bits[0];
  }
  return true;
}

static bool decode_bmp(const uint8_t* d, size_t n, ImageData& out) {
  if (n < 54 || d[0] != 'B' || d[1] != 'M')
    return false;
  if (rd32le(d + 14) != 40)
    return false;
  if (rd16le(d + 26) != 1)
    return false;
  const uint32_t bpp = rd16le(d + 28);
  const uint32_t compression = rd32le(d + 30);
  if (bpp != 8 && bpp != 24 && bpp != 32)
    return false;
  if (compression != 0)
    return false;

  const int32_t width32 = (int32_t)rd32le(d + 18);
  const int32_t height32 = (int32_t)rd32le(d + 22);
  if (width32 <= 0 || height32 == 0 || height32 == std::numeric_limits<int32_t>::min())
    return false;
  const uint32_t width = (uint32_t)width32;
  const uint32_t height = (uint32_t)(height32 < 0 ? -height32 : height32);
  if (width == 0 || height == 0)
    return false;

  const uint32_t pal_entries_hint = rd32le(d + 46);
  const uint32_t pal_important = rd32le(d + 50);
  const uint32_t off = rd32le(d + 10);
  if (off < 14 + 40)
    return false;

  unsigned pal_entries = 0;
  if (bpp == 8) {
    if (pal_entries_hint == 0)
      pal_entries = 256;
    else if (pal_entries_hint <= 256)
      pal_entries = pal_entries_hint;
    else
      return false;
    if (pal_important != 0 && pal_important > pal_entries)
      return false;
  }

  const size_t pal_bytes = (size_t)pal_entries * 4;
  if ((uint64_t)off < 14ull + 40ull + pal_bytes)
    return false;
  if ((uint64_t)off > n)
    return false;

  const uint64_t bits = (uint64_t)width * bpp;
  const uint64_t stride = ((bits + 31ull) / 32ull) * 4ull;
  uint64_t data_bytes = 0;
  if (!safe_uint64_mul(stride, height, &data_bytes))
    return false;
  if ((uint64_t)n < (uint64_t)off + data_bytes)
    return false;
  const uint32_t bi_size_image = rd32le(d + 34);
  if (bi_size_image != 0 && (uint64_t)bi_size_image != data_bytes)
    return false;

  if (bpp == 8) {
    const size_t image_bytes = (size_t)width * (size_t)height;
    if ((uint64_t)54 + pal_bytes > n)
      return false;
    out.w = width;
    out.h = height;
    out.mips = 1;
    out.pf = TexConvert::kP8;
    out.cube = false;
    out.bits.resize(image_bytes);
    out.palette_rgb.assign(3 * 256, 0);
    for (unsigned i = 0; i < pal_entries; ++i) {
      const size_t src = 54 + (size_t)i * 4;
      if (src + 2 >= n)
        return false;
      out.palette_rgb[i * 3 + 0] = d[src + 2];
      out.palette_rgb[i * 3 + 1] = d[src + 1];
      out.palette_rgb[i * 3 + 2] = d[src + 0];
    }
    for (uint32_t y = 0; y < height; ++y) {
      const uint32_t src = (height32 < 0) ? y : (height - 1u - y);
      const size_t file_off = (size_t)off + (size_t)src * stride;
      std::memcpy(&out.bits[(size_t)y * width], d + file_off, width);
    }
    out.file_format = D3DXIFF_BMP;
    return true;
  }

  out.w = width;
  out.h = height;
  out.mips = 1;
  out.pf = bpp == 32 ? TexConvert::kA8R8G8B8 : TexConvert::kR8G8B8;
  out.cube = false;
  const unsigned pitch = bpp == 32 ? 4 : 3;
  out.bits.resize((size_t)width * height * pitch);
  for (uint32_t y = 0; y < height; ++y) {
    const uint32_t src = (height32 < 0) ? y : (height - 1u - y);
    const uint8_t* srow = d + (size_t)off + (size_t)src * stride;
    for (uint32_t x = 0; x < width; ++x) {
      uint8_t* pdst = &out.bits[((size_t)y * width + x) * pitch];
      pdst[0] = srow[x * pitch + 0];
      pdst[1] = srow[x * pitch + 1];
      pdst[2] = srow[x * pitch + 2];
      if (pitch == 4)
        pdst[3] = srow[x * 4 + 3];
    }
  }
  out.file_format = D3DXIFF_BMP;
  return true;
}

static bool decode_tga(const uint8_t* d, size_t n, ImageData& out) {
  if (n < 18)
    return false;
  const uint8_t id_len = d[0];
  if (id_len != 0)
    return false; // out of scope: image ID field
  const uint8_t colormap_type = d[1];
  if (colormap_type != 0 && colormap_type != 1)
    return false;
  const uint8_t image_type = d[2];
  const bool rle = image_type == 9 || image_type == 10;
  if (image_type != 1 && image_type != 2 && image_type != 9 && image_type != 10)
    return false;
  const uint16_t first_entry = rd16le(d + 3);
  const uint16_t entry_count = rd16le(d + 5);
  const uint8_t entry_bits = d[7];
  const uint16_t x_origin = rd16le(d + 8);
  const uint16_t y_origin = rd16le(d + 10);
  const uint16_t width = rd16le(d + 12);
  const uint16_t height = rd16le(d + 14);
  const uint8_t bpp = d[16];
  const uint8_t descriptor = d[17];

  if (width == 0 || height == 0 || x_origin || y_origin)
    return false;
  if (bpp != 8 && bpp != 24 && bpp != 32)
    return false;
  if ((descriptor & 0x10u) != 0)
    return false; // right-to-left storage is out of scope
  if ((descriptor & 0xc0u) != 0)
    return false; // interleaving modes are out of scope

  const bool has_colormap = colormap_type != 0;
  if (has_colormap) {
    if (bpp != 8)
      return false;
    if (image_type != 1 && image_type != 9)
      return false;
    if (entry_count == 0 || entry_count > 256)
      return false;
    if (entry_bits != 16 && entry_bits != 24 && entry_bits != 32)
      return false;
  } else {
    if (bpp != 24 && bpp != 32)
      return false;
    if (image_type != 2 && image_type != 10)
      return false;
  }

  const size_t pal_bytes = has_colormap ? (size_t)entry_count * ((size_t)entry_bits / 8u) : 0;
  const size_t start = 18 + pal_bytes;
  if (n < start)
    return false;

  const size_t src_pitch = bpp / 8;
  const size_t total_px = (size_t)width * height;
  const unsigned pf = bpp == 8 ? TexConvert::kP8
                       : (bpp == 32 ? TexConvert::kA8R8G8B8 : TexConvert::kR8G8B8);
  const size_t dst_pitch = pf == TexConvert::kP8 ? 1 : (pf == TexConvert::kA8R8G8B8 ? 4 : 3);

  uint64_t needed_uncompressed = 0;
  if (!rle && !safe_uint64_mul(total_px, src_pitch, &needed_uncompressed))
    return false;
  if (!rle && n - start < needed_uncompressed)
    return false;

  out.w = width;
  out.h = height;
  out.mips = 1;
  out.pf = pf;
  out.cube = false;
  out.file_format = D3DXIFF_TGA;
  out.bits.assign(total_px * dst_pitch, 0);

  if (has_colormap) {
    out.palette_rgb.assign(3 * 256, 0);
    for (unsigned i = 0; i < entry_count; ++i) {
      const size_t src = 18 + (size_t)i * ((size_t)entry_bits / 8u);
      if (src + 2 >= n)
        return false;
      const size_t out_idx = (size_t)(first_entry + i) * 3;
      if (out_idx + 2 >= out.palette_rgb.size())
        continue;
      out.palette_rgb[out_idx + 0] = d[src + 2];
      out.palette_rgb[out_idx + 1] = d[src + 1];
      out.palette_rgb[out_idx + 2] = d[src + 0];
    }
  }

  const bool top_to_bottom = (descriptor & 0x20u) != 0;
  const uint8_t* src = d + start;
  size_t src_left = n - start;

  if (!rle) {
    const size_t rows = height;
    for (size_t y = 0; y < rows; ++y) {
      const size_t file_y = top_to_bottom ? y : (rows - 1 - y);
      const size_t img_y = y;
      for (size_t x = 0; x < width; ++x) {
        const uint8_t* p = src + (file_y * (size_t)width + x) * src_pitch;
        uint8_t* pdst = &out.bits[((img_y)*width + x) * dst_pitch];
        if (bpp >= 24) {
          pdst[0] = p[0];
          pdst[1] = p[1];
          pdst[2] = p[2];
          if (dst_pitch == 4)
            pdst[3] = bpp == 32 ? p[3] : 0xFF;
        } else {
          pdst[0] = p[0];
        }
      }
    }
    return true;
  }

  size_t px = 0;
  while (px < total_px) {
    if (src_left == 0)
      return false;
    const uint8_t packet = *src++;
    --src_left;
    const bool run = (packet & 0x80) != 0;
    const size_t count = (packet & 0x7F) + 1;
    if (run) {
      if (src_left < src_pitch)
        return false;
      const uint8_t* p = src;
      for (size_t i = 0; i < count && px < total_px; ++i, ++px) {
        uint8_t* pdst = &out.bits[px * dst_pitch];
        if (bpp >= 24) {
          pdst[0] = p[0];
          pdst[1] = p[1];
          pdst[2] = p[2];
          if (dst_pitch == 4)
            pdst[3] = bpp == 32 ? p[3] : 0xFF;
        } else {
          pdst[0] = p[0];
        }
      }
      src += src_pitch;
      src_left -= src_pitch;
    } else {
      if (src_left < count * src_pitch)
        return false;
      for (size_t i = 0; i < count && px < total_px; ++i, ++px) {
        const uint8_t* p = src + i * src_pitch;
        uint8_t* pdst = &out.bits[px * dst_pitch];
        if (bpp >= 24) {
          pdst[0] = p[0];
          pdst[1] = p[1];
          pdst[2] = p[2];
          if (dst_pitch == 4)
            pdst[3] = bpp == 32 ? p[3] : 0xFF;
        } else {
          pdst[0] = p[0];
        }
      }
      src += count * src_pitch;
      src_left -= count * src_pitch;
    }
  }
  return px == total_px;
}

static bool ppm_next_unsigned(const uint8_t* d, size_t n, size_t& i, unsigned& out) {
  auto is_ws = [](char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; };
  while (i < n) {
    const char c = (char)d[i];
    if (c == '#') {
      while (i < n && (char)d[i] != '\n')
        ++i;
      if (i < n)
        ++i;
      continue;
    }
    if (is_ws(c)) {
      ++i;
      continue;
    }
    break;
  }
  if (i >= n)
    return false;
  const char c = (char)d[i];
  if (c < '0' || c > '9')
    return false;
  uint64_t v = 0;
  while (i < n && (char)d[i] >= '0' && (char)d[i] <= '9') {
    if (v > std::numeric_limits<uint64_t>::max() / 10ull)
      return false;
    v = v * 10ull + (uint64_t)((char)d[i] - '0');
    if (v > 0xffffffffull)
      return false;
    ++i;
  }
  if (i >= n || !is_ws((char)d[i]))
    return false;
  out = (unsigned)v;
  ++i;
  return true;
}

static bool decode_ppm(const uint8_t* d, size_t n, ImageData& out) {
  if (n < 4 || d[0] != 'P' || d[1] != '6')
    return false;
  size_t i = 2;
  unsigned width = 0, height = 0, maxval = 0;
  if (!ppm_next_unsigned(d, n, i, width) || !ppm_next_unsigned(d, n, i, height) ||
      !ppm_next_unsigned(d, n, i, maxval))
    return false;
  if (width == 0 || height == 0 || maxval != 255)
    return false;
  if (width > 65535u || height > 65535u)
    return false;
  const size_t need = (size_t)width * (size_t)height * 3;
  if (n < i + need)
    return false;
  out.w = width;
  out.h = height;
  out.mips = 1;
  out.pf = TexConvert::kR8G8B8;
  out.cube = false;
  out.file_format = D3DXIFF_PPM;
  out.bits.assign(need, 0);
  for (size_t p = 0; p < need; p += 3) {
    out.bits[p + 0] = d[i + p + 2];
    out.bits[p + 1] = d[i + p + 1];
    out.bits[p + 2] = d[i + p + 0];
  }
  return true;
}

static constexpr uint64_t kReadyMaxPixels = 16ull * 1024ull * 1024ull;

static bool is_png_magic(const uint8_t* d, size_t n) {
  static const uint8_t png_magic[8] = {0x89u, 'P', 'N', 'G', 0x0du, 0x0au, 0x1au, 0x0au};
  return n >= 8u && std::memcmp(d, png_magic, 8u) == 0;
}

static bool is_jpg_magic(const uint8_t* d, size_t n) {
  return n >= 2u && d[0] == 0xffu && d[1] == 0xd8u;
}

static bool source_format_has_alpha_channel(Uint32 format) {
  const SDL_PixelFormatDetails* details = SDL_GetPixelFormatDetails((SDL_PixelFormat)format);
  return details != nullptr && details->Amask != 0u;
}

static bool fill_ready_surface(SDL_Surface* s, Uint32 source_format, unsigned file_format,
                               ImageData& out) {
  if (!s || s->w <= 0 || s->h <= 0 || !s->pixels || s->pitch <= 0)
    return false;
  const unsigned w = (unsigned)s->w;
  const unsigned h = (unsigned)s->h;
  const uint64_t pitch = (uint64_t)s->pitch;
  if (w > 32768u || h > 32768u)
    return false;
  if (pitch < (uint64_t)w * 4ull || (uint64_t)h * pitch > std::numeric_limits<size_t>::max())
    return false;

  uint64_t pixels = 0;
  uint64_t bytes4 = 0;
  if (!safe_uint64_mul((uint64_t)w, (uint64_t)h, &pixels) || pixels > kReadyMaxPixels)
    return false;
  if (!safe_uint64_mul(pixels, 4ull, &bytes4) || bytes4 > std::numeric_limits<size_t>::max())
    return false;

  const bool source_alpha = source_format_has_alpha_channel(source_format);
  bool has_alpha = source_alpha;
  uint8_t alpha_mod = 255u;
  if (!SDL_GetSurfaceAlphaMod(s, &alpha_mod))
    return false;
  if (alpha_mod != 255u)
    has_alpha = true;

  const uint8_t* p = (const uint8_t*)s->pixels;
  for (unsigned y = 0; y < h && !has_alpha; ++y) {
    const uint8_t* row = p + (size_t)y * (size_t)pitch;
    for (unsigned x = 0; x < w; ++x) {
      if (row[(size_t)x * 4u + 3u] != 255u) {
        has_alpha = true;
        break;
      }
    }
  }

  const unsigned bpp = has_alpha ? 4u : 3u;
  uint64_t bytes = 0;
  if (!safe_uint64_mul(pixels, (uint64_t)bpp, &bytes) || bytes > std::numeric_limits<size_t>::max())
    return false;

  try {
    out.bits.assign((size_t)bytes, 0u);
  } catch (...) {
    return false;
  }

  out.w = w;
  out.h = h;
  out.mips = 1u;
  out.cube = false;
  out.file_format = file_format;
  out.pf = has_alpha ? TexConvert::kA8R8G8B8 : TexConvert::kR8G8B8;

  for (unsigned y = 0; y < h; ++y) {
    const uint8_t* row = p + (size_t)y * (size_t)pitch;
    for (unsigned x = 0; x < w; ++x) {
      uint8_t* d = &out.bits[((size_t)y * (size_t)w + x) * bpp];
      d[0] = row[(size_t)x * 4u + 0u];
      d[1] = row[(size_t)x * 4u + 1u];
      d[2] = row[(size_t)x * 4u + 2u];
      if (has_alpha)
        d[3] = row[(size_t)x * 4u + 3u];
    }
  }
  return true;
}

static bool load_ready_surface(const uint8_t* d, size_t n, bool png, ImageData& out) {
  SDL_IOStream* io = SDL_IOFromConstMem(d, n);
  if (!io)
    return false;

  SDL_Surface* loaded = png ? IMG_LoadPNG_IO(io) : IMG_LoadJPG_IO(io);
  if (!loaded) {
    SDL_ClearError();
    SDL_CloseIO(io);
    return false;
  }

  SDL_Surface* bgra = loaded;
  bool converted = false;
  if (loaded->format != SDL_PIXELFORMAT_BGRA32) {
    bgra = SDL_ConvertSurface(loaded, SDL_PIXELFORMAT_BGRA32);
    converted = true;
    if (!bgra) {
      SDL_DestroySurface(loaded);
      SDL_ClearError();
      SDL_CloseIO(io);
      return false;
    }
  }

  const bool ok = fill_ready_surface(bgra, loaded->format, png ? D3DXIFF_PNG : D3DXIFF_JPG, out);
  if (converted)
    SDL_DestroySurface(loaded);
  SDL_DestroySurface(bgra);
  SDL_CloseIO(io);
  if (!ok)
    SDL_ClearError();
  return ok;
}

static bool decode_png(const uint8_t* d, size_t n, ImageData& out) {
  if (!is_png_magic(d, n))
    return false;
  return load_ready_surface(d, n, true, out);
}

static bool decode_jpg(const uint8_t* d, size_t n, ImageData& out) {
  if (!is_jpg_magic(d, n))
    return false;
  return load_ready_surface(d, n, false, out);
}

static HRESULT save_ready_surface(const char* filename, bool png, unsigned w, unsigned h,
                                  const std::vector<uint8_t>& bits, size_t pitch) {
  if (!filename || w == 0u || h == 0u || pitch != (size_t)w * 4u)
    return D3DERR_INVALIDCALL;
  if (w > (unsigned)std::numeric_limits<int>::max() ||
      h > (unsigned)std::numeric_limits<int>::max() ||
      pitch > (size_t)std::numeric_limits<int>::max())
    return D3DERR_INVALIDCALL;

  SDL_Surface* s = SDL_CreateSurfaceFrom((int)w, (int)h, SDL_PIXELFORMAT_BGRA32,
                                         (void*)bits.data(), (int)pitch);
  if (!s)
    return E_OUTOFMEMORY;

  const bool ok = png ? IMG_SavePNG(s, filename) : IMG_SaveJPG(s, filename, 75);
  SDL_DestroySurface(s);
  if (!ok) {
    SDL_ClearError();
    return D3DERR_NOTAVAILABLE;
  }
  return 0;
}

static bool decode_image(const void* data, size_t size, ImageData& out) {
  const uint8_t* d = (const uint8_t*)data;
  if (!d || size == 0)
    return false;
  if (!(decode_dds(d, size, out) || decode_bmp(d, size, out) || decode_tga(d, size, out) ||
        decode_ppm(d, size, out) || decode_png(d, size, out) || decode_jpg(d, size, out)))
    return false;
  if (!out.cube && out.mip_bits.empty())
    out.mip_bits.push_back(out.bits);
  return true;
}

static void fill_image_info(const ImageData& img, D3DXIMAGE_INFO* info) {
  if (!info)
    return;
  info->Width = img.w;
  info->Height = img.h;
  info->Depth = 1;
  info->MipLevels = img.mips;
  info->Format = d3d_for_pf(img.pf);
  info->ResourceType = img.cube ? D3DRTYPE_CUBETEXTURE : D3DRTYPE_TEXTURE;
  info->ImageFileFormat = static_cast<D3DXIMAGE_FILEFORMAT>(img.file_format);
}

static bool supported_filter(DWORD filter) {
  switch (filter) {
  case D3DX_FILTER_NONE:
  case D3DX_FILTER_POINT:
  case D3DX_FILTER_TRIANGLE:
    return true;
  default:
    return false;
  }
}

static bool decode_to_argb(const ImageData& img, std::vector<uint8_t>& out_argb);

static HRESULT apply_selected_color_key(ImageData& selected, D3DCOLOR color_key) {
  if (color_key == 0)
    return 0;
  std::vector<uint8_t> argb;
  if (!decode_to_argb(selected, argb))
    return D3DERR_INVALIDCALL;
  for (size_t i = 0; i + 3 < argb.size(); i += 4) {
    const uint32_t px = (uint32_t)argb[i] | ((uint32_t)argb[i + 1] << 8) |
                        ((uint32_t)argb[i + 2] << 16) | ((uint32_t)argb[i + 3] << 24);
    if (px == (uint32_t)color_key) {
      argb[i] = argb[i + 1] = argb[i + 2] = argb[i + 3] = 0;
    }
  }
  selected.pf = TexConvert::kA8R8G8B8;
  selected.bits = std::move(argb);
  selected.mip_bits.clear();
  selected.cube_mips.clear();
  selected.w = selected.w;
  selected.h = selected.h;
  return 0;
}

static bool rect_valid(const RECT& r) {
  return r.left >= 0 && r.top >= 0 && r.right > r.left && r.bottom > r.top;
}

static unsigned bytes_per_pixel(unsigned pf) {
  switch (pf) {
  case TexConvert::kP8:
    return 1u;
  case TexConvert::kR8G8B8:
    return 3u;
  case TexConvert::kR5G6B5:
  case TexConvert::kX1R5G5B5:
  case TexConvert::kA1R5G5B5:
  case TexConvert::kA4R4G4B4:
    return 2u;
  case TexConvert::kA8R8G8B8:
  case TexConvert::kX8R8G8B8:
    return 4u;
  default:
    return 0u;
  }
}

static unsigned block_bytes(unsigned pf) {
  if (!TexConvert::IsBlock(pf))
    return 0u;
  return pf == TexConvert::kDxt1 ? 8u : 16u;
}

static HRESULT safe_checked_image_size(unsigned w, unsigned h, uint64_t* pixels, uint64_t* bytes) {
  if (!safe_uint64_mul((uint64_t)w, (uint64_t)h, pixels))
    return D3DERR_INVALIDCALL;
  return safe_uint64_mul(*pixels, 4u, bytes);
}

// Builds a tight selected image from raw source memory while honoring the
// original pitch and source-rectangle left/top. The source_size parameter is
// SIZE_MAX for D3DXLoadSurfaceFromMemory (the API has no byte count); callers
// still get overflow and arithmetic validation.
static HRESULT build_selected_memory_image(const void* source, D3DFORMAT format, UINT pitch,
                                           const RECT* sr, ImageData& out,
                                           size_t source_size = std::numeric_limits<size_t>::max()) {
  out = ImageData{};
  if (!source || !sr)
    return D3DERR_INVALIDCALL;
  const unsigned pf = pf_for_d3d(format);
  if (pf == 0)
    return D3DERR_NOTAVAILABLE;
  const RECT r = *sr;
  if (!rect_valid(r))
    return D3DERR_INVALIDCALL;

  const unsigned width = (unsigned)(r.right - r.left);
  const unsigned height = (unsigned)(r.bottom - r.top);
  if (width == 0 || height == 0)
    return D3DERR_INVALIDCALL;

  out.w = width;
  out.h = height;
  out.mips = 1;
  out.pf = pf;
  out.cube = false;
  out.file_format = D3DXIFF_DDS;

  const bool compressed = TexConvert::IsBlock(pf);
  if (!compressed) {
    const unsigned bpp = bytes_per_pixel(pf);
    if (bpp == 0)
      return D3DERR_INVALIDCALL;
    uint64_t row = 0;
    uint64_t rows = (uint64_t)height;
    if (!safe_uint64_mul((uint64_t)width, bpp, &row) || pitch < row ||
        !safe_uint64_mul(row, rows, &row))
      return D3DERR_INVALIDCALL;
    uint64_t total = 0;
    if (!safe_uint64_mul((uint64_t)TexConvert::RowPitch(pf, width), rows, &total) ||
        total > std::numeric_limits<size_t>::max())
      return D3DERR_INVALIDCALL;
    out.bits.resize((size_t)total);
    const size_t payload_row = (size_t)width * bpp;
    for (unsigned y = 0; y < height; ++y) {
      uint64_t offset = 0;
      if (!safe_uint64_mul((uint64_t)(r.top + y), (uint64_t)pitch, &offset))
        return D3DERR_INVALIDCALL;
      uint64_t row_offset = 0;
      if (!safe_uint64_mul((uint64_t)r.left, bpp, &row_offset))
        return D3DERR_INVALIDCALL;
      uint64_t src_off = 0;
      if (!safe_uint64_add(offset, row_offset, &src_off))
        return D3DERR_INVALIDCALL;
      uint64_t end = 0;
      if (!safe_uint64_add(src_off, payload_row, &end) ||
          end > (uint64_t)source_size)
        return D3DERR_INVALIDCALL;
      std::memcpy(&out.bits[(size_t)y * payload_row],
                  (const uint8_t*)source + (size_t)src_off, payload_row);
    }
    return 0;
  }

  // The final 2x2/1x1 mip still occupies one complete compressed block.
  // Raw-memory input has no surface extent; permit these only from origin.
  if (r.left % 4 != 0 || r.top % 4 != 0 ||
      (width % 4 != 0 && !(r.left == 0 && width < 4)) ||
      (height % 4 != 0 && !(r.top == 0 && height < 4)))
    return D3DERR_INVALIDCALL;
  const unsigned block = block_bytes(pf);
  if (block == 0)
    return D3DERR_INVALIDCALL;
  uint64_t row = 0;
  if (!safe_uint64_mul((uint64_t)((width + 3u) / 4u), block, &row) || pitch < row)
    return D3DERR_INVALIDCALL;
  const uint64_t block_rows = (uint64_t)((height + 3u) / 4u);
  uint64_t total = 0;
  if (!safe_uint64_mul((uint64_t)TexConvert::RowPitch(pf, width), block_rows, &total) ||
      total > std::numeric_limits<size_t>::max())
    return D3DERR_INVALIDCALL;
  out.bits.resize((size_t)total);
  const size_t payload_row = (size_t)TexConvert::RowPitch(pf, width);
  for (uint64_t y = 0; y < block_rows; ++y) {
    const uint64_t block_top = (uint64_t)r.top / 4ull + y;
    const uint64_t block_left = (uint64_t)r.left / 4ull;
    uint64_t offset = 0;
    if (!safe_uint64_mul(block_top, (uint64_t)pitch, &offset))
      return D3DERR_INVALIDCALL;
    uint64_t row_offset = 0;
    if (!safe_uint64_mul(block_left, block, &row_offset))
      return D3DERR_INVALIDCALL;
    uint64_t src_off = 0;
    if (!safe_uint64_add(offset, row_offset, &src_off))
      return D3DERR_INVALIDCALL;
    uint64_t end = 0;
    if (!safe_uint64_add(src_off, payload_row, &end) ||
        end > (uint64_t)source_size)
      return D3DERR_INVALIDCALL;
    std::memcpy(&out.bits[(size_t)y * payload_row],
                (const uint8_t*)source + (size_t)src_off, payload_row);
  }
  return 0;
}

static HRESULT crop_decoded_image(const ImageData& src, const RECT* sr, ImageData& out) {
  if (!sr) {
    out = src;
    return 0;
  }
  if (!rect_valid(*sr) || sr->right > (LONG)src.w || sr->bottom > (LONG)src.h)
    return D3DERR_INVALIDCALL;
  out = src;
  const RECT r = *sr;
  if (r.left == 0 && r.top == 0 && r.right == (LONG)src.w && r.bottom == (LONG)src.h)
    return 0;

  const bool compressed = TexConvert::IsBlock(src.pf);
  const unsigned width = (unsigned)(r.right - r.left);
  const unsigned height = (unsigned)(r.bottom - r.top);
  if (width == 0 || height == 0)
    return D3DERR_INVALIDCALL;
  out.w = width;
  out.h = height;
  out.mips = 1;
  out.cube = false;

  const unsigned src_row_pitch = TexConvert::RowPitch(src.pf, src.w);
  const uint64_t src_rows = compressed ? (uint64_t)TexConvert::RowCount(src.pf, src.h)
                                       : (uint64_t)src.h;
  uint64_t src_total = 0;
  if (!safe_uint64_mul((uint64_t)src_row_pitch, src_rows, &src_total) ||
      src_total > std::numeric_limits<size_t>::max() || src.bits.size() < (size_t)src_total)
    return D3DERR_INVALIDCALL;

  if (!compressed) {
    const unsigned bpp = bytes_per_pixel(src.pf);
    if (bpp == 0)
      return D3DERR_INVALIDCALL;
    const size_t payload_row = (size_t)width * bpp;
    uint64_t total = 0;
    if (!safe_uint64_mul((uint64_t)payload_row, (uint64_t)height, &total) ||
        total > std::numeric_limits<size_t>::max())
      return D3DERR_INVALIDCALL;
    out.bits.resize((size_t)total);
    for (unsigned y = 0; y < height; ++y) {
      uint64_t src_off = 0;
      if (!safe_uint64_mul((uint64_t)(r.top + y), src_row_pitch, &src_off))
        return D3DERR_INVALIDCALL;
      uint64_t add = 0;
      if (!safe_uint64_mul((uint64_t)r.left, bpp, &add))
        return D3DERR_INVALIDCALL;
      uint64_t start = 0;
      if (!safe_uint64_add(src_off, add, &start))
        return D3DERR_INVALIDCALL;
      uint64_t end = 0;
      if (!safe_uint64_add(start, payload_row, &end) || end > src.bits.size())
        return D3DERR_INVALIDCALL;
      std::memcpy(&out.bits[(size_t)y * payload_row], &src.bits[(size_t)start], payload_row);
    }
    return 0;
  }

  if (r.left % 4 != 0 || r.top % 4 != 0 || r.right % 4 != 0 || r.bottom % 4 != 0 ||
      width % 4 != 0 || height % 4 != 0)
    return D3DERR_INVALIDCALL;
  const unsigned block = block_bytes(src.pf);
  if (block == 0)
    return D3DERR_INVALIDCALL;
  const size_t payload_row = (size_t)TexConvert::RowPitch(src.pf, width);
  const uint64_t block_rows = (uint64_t)((height + 3u) / 4u);
  uint64_t total = 0;
  if (!safe_uint64_mul((uint64_t)payload_row, block_rows, &total) ||
      total > std::numeric_limits<size_t>::max())
    return D3DERR_INVALIDCALL;
  out.bits.resize((size_t)total);
  for (uint64_t y = 0; y < block_rows; ++y) {
    const uint64_t src_block_row = (uint64_t)r.top / 4ull + y;
    const uint64_t src_block_col = (uint64_t)r.left / 4ull;
    uint64_t start = 0;
    if (!safe_uint64_mul(src_block_row, src_row_pitch, &start))
      return D3DERR_INVALIDCALL;
    uint64_t add = 0;
    if (!safe_uint64_mul(src_block_col, block, &add))
      return D3DERR_INVALIDCALL;
    uint64_t src_off = 0;
    if (!safe_uint64_add(start, add, &src_off))
      return D3DERR_INVALIDCALL;
    uint64_t end = 0;
    if (!safe_uint64_add(src_off, payload_row, &end) || end > src.bits.size())
      return D3DERR_INVALIDCALL;
    std::memcpy(&out.bits[(size_t)y * payload_row], &src.bits[(size_t)src_off], payload_row);
  }
  return 0;
}

static bool decode_to_argb(const ImageData& img, std::vector<uint8_t>& out_argb) {
  if (img.w == 0 || img.h == 0 || img.bits.empty())
    return false;
  uint64_t pixels = 0;
  uint64_t bytes = 0;
  if (safe_checked_image_size(img.w, img.h, &pixels, &bytes) < 0)
    return false;
  out_argb.resize((size_t)bytes);

  TexConvert::FImage dst;
  dst.Format = TexConvert::kA8R8G8B8;
  dst.Width = img.w;
  dst.Height = img.h;
  dst.Pitch = TexConvert::RowPitch(TexConvert::kA8R8G8B8, img.w);
  dst.Bits = out_argb.data();

  TexConvert::FSource src;
  src.Format = img.pf;
  src.Width = img.w;
  src.Height = img.h;
  src.Pitch = TexConvert::RowPitch(img.pf, img.w);
  src.Bits = img.bits.data();
  src.PaletteRgb = img.palette_rgb.empty() ? nullptr : img.palette_rgb.data();
  return TexConvert::Load(dst, src) != TexConvert::EResult::Failed;
}

static std::vector<uint8_t> resample_point_d3d(const std::vector<uint8_t>& src, unsigned sw,
                                               unsigned sh, unsigned dw, unsigned dh) {
  std::vector<uint8_t> out((size_t)dw * dh * 4);
  for (unsigned y = 0; y < dh; ++y) {
    // Direct3D texture-sampling convention: a destination texel centre maps to
    // (dst + 0.5) * scale - 0.5 source texels, and D3DX_FILTER_POINT picks the
    // nearest source texel.  Half-up rounding is explicit instead of relying
    // on the current C++ standard library rounding mode.
    double fy = ((double)y + 0.5) * (double)sh / (double)dh - 0.5;
    if (fy < 0.0)
      fy = 0.0;
    if (fy > (double)(sh ? sh - 1u : 0u))
      fy = (double)(sh ? sh - 1u : 0u);
    const unsigned sy = (unsigned)std::floor(fy + 0.5);

    for (unsigned x = 0; x < dw; ++x) {
      double fx = ((double)x + 0.5) * (double)sw / (double)dw - 0.5;
      if (fx < 0.0)
        fx = 0.0;
      if (fx > (double)(sw ? sw - 1u : 0u))
        fx = (double)(sw ? sw - 1u : 0u);
      const unsigned sx = (unsigned)std::floor(fx + 0.5);

      const uint8_t* s = &src[((size_t)sy * sw + sx) * 4];
      uint8_t* p = &out[((size_t)y * dw + x) * 4];
      p[0] = s[0];
      p[1] = s[1];
      p[2] = s[2];
      p[3] = s[3];
    }
  }
  return out;
}

// D3DX_FILTER_TRIANGLE is the documented triangle/tent resampling kernel.
// For each destination centre mapped into source texel-centre coordinates,
// c = (dst + 0.5) * scale - 0.5, the source weight is
//     max(0, 1 - abs(src_centre - c) / max(1, scale)),
// normalized along each separable axis.  Rounding is half-up:
// floor(component + 0.5), with alpha interpolated as an ordinary component.
static bool compute_tent_weights(unsigned dest_count, unsigned src_count,
                                 std::vector<std::vector<double>>& weights) {
  weights.assign(dest_count, std::vector<double>(src_count, 0.0));
  if (dest_count == 0 || src_count == 0)
    return false;
  const double scale = (double)src_count / (double)dest_count;
  const double radius = scale > 1.0 ? scale : 1.0;
  const double max_c = (double)(src_count ? src_count - 1u : 0u);
  for (unsigned d = 0; d < dest_count; ++d) {
    double c = ((double)d + 0.5) * scale - 0.5;
    if (c < 0.0)
      c = 0.0;
    if (c > max_c)
      c = max_c;
    double sum = 0.0;
    for (unsigned s = 0; s < src_count; ++s) {
      const double dist = std::abs((double)s - c);
      double w = 1.0 - dist / radius;
      if (w < 0.0)
        w = 0.0;
      weights[d][s] = w;
      sum += w;
    }
    if (sum <= 0.0) {
      unsigned nearest = (unsigned)std::floor(c + 0.5);
      if (nearest >= src_count)
        nearest = src_count - 1u;
      std::fill(weights[d].begin(), weights[d].end(), 0.0);
      weights[d][nearest] = 1.0;
      sum = 1.0;
    } else {
      for (double& w : weights[d])
        w /= sum;
    }
  }
  return true;
}

static std::vector<uint8_t> resample_triangle_tent_d3d(const std::vector<uint8_t>& src,
                                                       unsigned sw, unsigned sh,
                                                       unsigned dw, unsigned dh) {
  std::vector<uint8_t> out((size_t)dw * dh * 4);
  if (dw == 0 || dh == 0 || sw == 0 || sh == 0)
    return out;
  std::vector<std::vector<double>> wx;
  std::vector<std::vector<double>> wy;
  if (!compute_tent_weights(dw, sw, wx) || !compute_tent_weights(dh, sh, wy))
    return out;
  for (unsigned y = 0; y < dh; ++y) {
    for (unsigned x = 0; x < dw; ++x) {
      double acc[4] = {0.0, 0.0, 0.0, 0.0};
      for (unsigned sy = 0; sy < sh; ++sy) {
        const double wy_weight = wy[y][sy];
        if (wy_weight == 0.0)
          continue;
        for (unsigned sx = 0; sx < sw; ++sx) {
          const double wx_weight = wx[x][sx];
          if (wx_weight == 0.0)
            continue;
          const double w = wx_weight * wy_weight;
          const uint8_t* p = &src[((size_t)sy * sw + sx) * 4];
          acc[0] += w * (double)p[0];
          acc[1] += w * (double)p[1];
          acc[2] += w * (double)p[2];
          acc[3] += w * (double)p[3];
        }
      }
      uint8_t* p = &out[((size_t)y * dw + x) * 4];
      for (int c = 0; c < 4; ++c) {
        double v = acc[c];
        if (v < 0.0)
          v = 0.0;
        if (v > 255.0)
          v = 255.0;
        p[c] = (uint8_t)std::floor(v + 0.5);
      }
    }
  }
  return out;
}

static HRESULT make_transparent_argb_image(const ImageData& img, unsigned destW,
                                           unsigned destH, ImageData& out) {
  if (destW == 0 || destH == 0)
    return D3DERR_INVALIDCALL;
  uint64_t pixels = 0;
  uint64_t bytes = 0;
  const HRESULT size_hr = safe_checked_image_size(destW, destH, &pixels, &bytes);
  if (size_hr < 0)
    return size_hr;

  std::vector<uint8_t> src_argb;
  if (!decode_to_argb(img, src_argb))
    return D3DERR_INVALIDCALL;

  out = ImageData{};
  out.w = destW;
  out.h = destH;
  out.mips = 1;
  out.pf = TexConvert::kA8R8G8B8;
  out.cube = false;
  out.file_format = img.file_format;
  out.bits.assign((size_t)bytes, 0u);

  const unsigned copy_w = std::min(img.w, destW);
  const unsigned copy_h = std::min(img.h, destH);
  for (unsigned y = 0; y < copy_h; ++y) {
    const size_t s_off = ((size_t)y * img.w) * 4u;
    const size_t d_off = ((size_t)y * destW) * 4u;
    std::memcpy(&out.bits[d_off], &src_argb[s_off], (size_t)copy_w * 4u);
  }
  return 0;
}

static HRESULT apply_filter_none(const ImageData& selected, unsigned destW, unsigned destH,
                                 ImageData& final) {
  if (selected.w == destW && selected.h == destH) {
    final = selected;
    return 0;
  }
  return make_transparent_argb_image(selected, destW, destH, final);
}

static HRESULT apply_filter_point(const ImageData& selected, unsigned destW, unsigned destH,
                                  ImageData& final) {
  if (selected.w == destW && selected.h == destH) {
    final = selected;
    return 0;
  }
  std::vector<uint8_t> src_argb;
  if (!decode_to_argb(selected, src_argb))
    return D3DERR_INVALIDCALL;
  std::vector<uint8_t> sampled = resample_point_d3d(src_argb, selected.w, selected.h,
                                                    destW, destH);
  final = ImageData{};
  final.w = destW;
  final.h = destH;
  final.mips = 1;
  final.pf = TexConvert::kA8R8G8B8;
  final.cube = false;
  final.file_format = selected.file_format;
  final.bits = std::move(sampled);
  return 0;
}

static HRESULT apply_filter_triangle_tent(const ImageData& selected, unsigned destW,
                                          unsigned destH, ImageData& final) {
  if (selected.w == destW && selected.h == destH) {
    final = selected;
    return 0;
  }
  std::vector<uint8_t> src_argb;
  if (!decode_to_argb(selected, src_argb))
    return D3DERR_INVALIDCALL;
  std::vector<uint8_t> sampled =
      resample_triangle_tent_d3d(src_argb, selected.w, selected.h, destW, destH);
  final = ImageData{};
  final.w = destW;
  final.h = destH;
  final.mips = 1;
  final.pf = TexConvert::kA8R8G8B8;
  final.cube = false;
  final.file_format = selected.file_format;
  final.bits = std::move(sampled);
  return 0;
}

static HRESULT apply_d3dx_filter_to_selected(const ImageData& selected,
                                             const void* selected_pixels,
                                             unsigned destW, unsigned destH,
                                             DWORD filter, ImageData& final) {
  (void)selected_pixels;
  switch (filter) {
  case D3DX_FILTER_NONE:
    return apply_filter_none(selected, destW, destH, final);
  case D3DX_FILTER_POINT:
    return apply_filter_point(selected, destW, destH, final);
  case D3DX_FILTER_TRIANGLE:
    return apply_filter_triangle_tent(selected, destW, destH, final);
  default:
    return D3DERR_NOTAVAILABLE;
  }
}

// ---------------------------------------------------------------------------
// Real D3D8 COM helpers for surface/texture bits (LockRect/UnlockRect).
// ---------------------------------------------------------------------------
static HRESULT get_surface_rect(LPDIRECT3DSURFACE8 surface, const RECT* dest_rect, RECT* out_rect,
                                unsigned* out_w, unsigned* out_h) {
  D3DSURFACE_DESC desc{};
  HRESULT hr = surface->GetDesc(&desc);
  if (hr < 0)
    return hr;
  RECT full{0, 0, (LONG)desc.Width, (LONG)desc.Height};
  const RECT r = dest_rect ? *dest_rect : full;
  if (r.left < 0 || r.top < 0 || r.right <= r.left || r.bottom <= r.top)
    return D3DERR_INVALIDCALL;
  if (r.right > (LONG)desc.Width || r.bottom > (LONG)desc.Height)
    return D3DERR_INVALIDCALL;
  *out_rect = r;
  *out_w = (unsigned)(r.right - r.left);
  *out_h = (unsigned)(r.bottom - r.top);
  return 0;
}

static bool compressed_rect_allowed(D3DFORMAT format, const RECT& r,
                                    unsigned width, unsigned height) {
  const unsigned pf = pf_for_d3d(format);
  if (pf == 0 || !TexConvert::IsBlock(pf))
    return true;
  return r.left % 4 == 0 && r.top % 4 == 0 &&
         (r.right % 4 == 0 || r.right == (LONG)width) &&
         (r.bottom % 4 == 0 || r.bottom == (LONG)height);
}

static HRESULT validate_surface_rect(LPDIRECT3DSURFACE8 s, const RECT* rect, D3DSURFACE_DESC* local,
                                     RECT* full_rect, bool* compressed_out) {
  if (!rect || !s || !local || !full_rect)
    return D3DERR_INVALIDCALL;
  HRESULT hr = s->GetDesc(local);
  if (hr < 0)
    return hr;
  const RECT r = *rect;
  const bool compressed = TexConvert::IsBlock(pf_for_d3d(local->Format));
  if (r.left < 0 || r.top < 0 || r.right <= r.left || r.bottom <= r.top)
    return D3DERR_INVALIDCALL;
  if (r.right > (LONG)local->Width || r.bottom > (LONG)local->Height)
    return D3DERR_INVALIDCALL;
  if (compressed && !compressed_rect_allowed(local->Format, r, local->Width, local->Height))
    return D3DERR_INVALIDCALL;
  *full_rect = r;
  *compressed_out = compressed;
  return 0;
}

static HRESULT unlock_surface_checked(LPDIRECT3DSURFACE8 s) {
  const HRESULT unlock_hr = s->UnlockRect();
  return unlock_hr;
}

static HRESULT read_surface(LPDIRECT3DSURFACE8 s, const RECT* rect, std::vector<uint8_t>& bits,
                            size_t* pitch, D3DSURFACE_DESC* desc) {
  bits.clear();
  if (pitch)
    *pitch = 0;
  if (!s || !rect)
    return D3DERR_INVALIDCALL;
  D3DSURFACE_DESC local{};
  RECT r{};
  bool compressed = false;
  HRESULT hr = validate_surface_rect(s, rect, &local, &r, &compressed);
  if (hr < 0)
    return hr;

  D3DLOCKED_RECT lr{};
  hr = s->LockRect(&lr, &r, 0);
  if (hr < 0)
    return hr;

  const unsigned pf = pf_for_d3d(local.Format);
  if (pf == 0 || !lr.pBits || lr.Pitch <= 0) {
    const HRESULT unlock_hr = unlock_surface_checked(s);
    if (unlock_hr != 0) return unlock_hr;
    return D3DERR_INVALIDCALL;
  }

  const unsigned payload_row = TexConvert::RowPitch(pf, (unsigned)(r.right - r.left));
  const uint64_t rows = compressed ? (uint64_t)TexConvert::RowCount(pf, (unsigned)(r.bottom - r.top))
                                   : (uint64_t)(r.bottom - r.top);
  if (payload_row == 0 || rows == 0 || (unsigned)payload_row > (unsigned)lr.Pitch) {
    const HRESULT unlock_hr = unlock_surface_checked(s);
    if (unlock_hr != 0) return unlock_hr;
    return D3DERR_INVALIDCALL;
  }
  uint64_t total = 0;
  if (!safe_uint64_mul((uint64_t)payload_row, rows, &total) ||
      total > std::numeric_limits<size_t>::max()) {
    const HRESULT unlock_hr = unlock_surface_checked(s);
    if (unlock_hr != 0) return unlock_hr;
    return D3DERR_INVALIDCALL;
  }
  try {
    bits.resize((size_t)total);
  } catch (...) {
    const HRESULT unlock_hr = unlock_surface_checked(s);
    if (unlock_hr != 0) return unlock_hr;
    return E_OUTOFMEMORY;
  }

  for (uint64_t y = 0; y < rows; ++y) {
    const uint8_t* src = (const uint8_t*)lr.pBits + (size_t)y * (size_t)lr.Pitch;
    std::memcpy(&bits[(size_t)y * (size_t)payload_row], src, (size_t)payload_row);
  }
  if (pitch)
    *pitch = payload_row;
  if (desc)
    *desc = local;
  const HRESULT unlock_hr = unlock_surface_checked(s);
  if (unlock_hr != 0) return unlock_hr;
  return hr;
}

static HRESULT write_surface(LPDIRECT3DSURFACE8 s, const RECT* rect, const uint8_t* bits,
                             size_t bits_size, unsigned pitch) {
  if (!s || !rect || !bits || bits_size == 0)
    return D3DERR_INVALIDCALL;
  D3DSURFACE_DESC local{};
  RECT r{};
  bool compressed = false;
  HRESULT hr = validate_surface_rect(s, rect, &local, &r, &compressed);
  if (hr < 0)
    return hr;

  D3DLOCKED_RECT lr{};
  hr = s->LockRect(&lr, &r, 0);
  if (hr < 0)
    return hr;

  const unsigned pf = pf_for_d3d(local.Format);
  if (pf == 0 || !lr.pBits || lr.Pitch <= 0) {
    const HRESULT unlock_hr = unlock_surface_checked(s);
    if (unlock_hr != 0) return unlock_hr;
    return D3DERR_INVALIDCALL;
  }

  const unsigned payload_row = TexConvert::RowPitch(pf, (unsigned)(r.right - r.left));
  const uint64_t rows =
      compressed ? (uint64_t)TexConvert::RowCount(pf, (unsigned)(r.bottom - r.top))
                 : (uint64_t)(r.bottom - r.top);
  if (payload_row == 0 || rows == 0 || pitch < payload_row || (unsigned)pitch > (unsigned)lr.Pitch) {
    const HRESULT unlock_hr = unlock_surface_checked(s);
    if (unlock_hr != 0) return unlock_hr;
    return D3DERR_INVALIDCALL;
  }
  uint64_t source_bytes = 0;
  if (!safe_uint64_mul((uint64_t)pitch, rows, &source_bytes) ||
      source_bytes > std::numeric_limits<size_t>::max() || bits_size < (size_t)source_bytes) {
    const HRESULT unlock_hr = unlock_surface_checked(s);
    if (unlock_hr != 0) return unlock_hr;
    return D3DERR_INVALIDCALL;
  }
  uint64_t total = 0;
  if (!safe_uint64_mul((uint64_t)payload_row, rows, &total) ||
      total > std::numeric_limits<size_t>::max()) {
    const HRESULT unlock_hr = unlock_surface_checked(s);
    if (unlock_hr != 0) return unlock_hr;
    return D3DERR_INVALIDCALL;
  }

  for (uint64_t y = 0; y < rows; ++y) {
    std::memcpy((uint8_t*)lr.pBits + (size_t)y * (size_t)lr.Pitch, bits + (size_t)y * (size_t)pitch,
                (size_t)payload_row);
  }
  const HRESULT unlock_hr = unlock_surface_checked(s);
  if (unlock_hr != 0) return unlock_hr;
  return hr;
}

static HRESULT unlock_texture_checked(LPDIRECT3DTEXTURE8 tex, UINT level) {
  return tex->UnlockRect(level);
}

static HRESULT write_texture_level(LPDIRECT3DTEXTURE8 tex, UINT level, const RECT* rect,
                                   const uint8_t* bits, size_t bits_size, UINT pitch) {
  if (!tex || !rect || !bits || bits_size == 0)
    return D3DERR_INVALIDCALL;
  D3DSURFACE_DESC desc{};
  HRESULT hr = tex->GetLevelDesc(level, &desc);
  if (hr < 0)
    return hr;

  RECT r = *rect;
  if (r.left < 0 || r.top < 0 || r.right <= r.left || r.bottom <= r.top)
    return D3DERR_INVALIDCALL;
  if (r.right > (LONG)desc.Width || r.bottom > (LONG)desc.Height)
    return D3DERR_INVALIDCALL;
  if (!compressed_rect_allowed(desc.Format, r, desc.Width, desc.Height))
    return D3DERR_INVALIDCALL;
  const bool compressed = TexConvert::IsBlock(pf_for_d3d(desc.Format));

  D3DLOCKED_RECT lr{};
  hr = tex->LockRect(level, &lr, &r, 0);
  if (hr < 0)
    return hr;

  const unsigned pf = pf_for_d3d(desc.Format);
  if (pf == 0 || !lr.pBits || lr.Pitch <= 0) {
    const HRESULT unlock_hr = unlock_texture_checked(tex, level);
    if (unlock_hr != 0) return unlock_hr;
    return D3DERR_INVALIDCALL;
  }

  const unsigned payload_row = TexConvert::RowPitch(pf, (unsigned)(r.right - r.left));
  const uint64_t rows = compressed ? (uint64_t)TexConvert::RowCount(pf, (unsigned)(r.bottom - r.top))
                                   : (uint64_t)(r.bottom - r.top);
  if (payload_row == 0 || rows == 0 || pitch < payload_row || pitch > (unsigned)lr.Pitch) {
    const HRESULT unlock_hr = unlock_texture_checked(tex, level);
    if (unlock_hr != 0) return unlock_hr;
    return D3DERR_INVALIDCALL;
  }
  uint64_t source_bytes = 0;
  if (!safe_uint64_mul((uint64_t)pitch, rows, &source_bytes) ||
      source_bytes > std::numeric_limits<size_t>::max() || bits_size < (size_t)source_bytes) {
    const HRESULT unlock_hr = unlock_texture_checked(tex, level);
    if (unlock_hr != 0) return unlock_hr;
    return D3DERR_INVALIDCALL;
  }

  for (uint64_t y = 0; y < rows; ++y) {
    std::memcpy((uint8_t*)lr.pBits + (size_t)y * (size_t)lr.Pitch, bits + (size_t)y * (size_t)pitch,
                (size_t)payload_row);
  }
  const HRESULT unlock_hr = unlock_texture_checked(tex, level);
  if (unlock_hr != 0) return unlock_hr;
  return hr;
}

// ---------------------------------------------------------------------------
// Conversion via the project's portable TexConvert.
// ---------------------------------------------------------------------------
static HRESULT convert_selected_image_into_surface(LPDIRECT3DSURFACE8 surface, const RECT* dest_rect,
                                                   const ImageData& selected,
                                                   D3DCOLOR color_key) {
  if (!surface || !dest_rect || selected.w == 0 || selected.h == 0 || selected.bits.empty())
    return D3DERR_INVALIDCALL;
  RECT dr{};
  unsigned destW = 0, destH = 0;
  HRESULT hr = get_surface_rect(surface, dest_rect, &dr, &destW, &destH);
  if (hr < 0)
    return hr;

  D3DLOCKED_RECT lr{};
  hr = surface->LockRect(&lr, &dr, 0);
  if (hr < 0)
    return hr;

  D3DSURFACE_DESC desc{};
  hr = surface->GetDesc(&desc);
  if (hr < 0) {
    const HRESULT unlock_hr = unlock_surface_checked(surface);
    if (unlock_hr != 0) return unlock_hr;
    return hr;
  }
  TexConvert::FImage dst;
  dst.Format = pf_for_d3d(desc.Format);
  if (dst.Format == 0) {
    const HRESULT unlock_hr = unlock_surface_checked(surface);
    if (unlock_hr != 0) return unlock_hr;
    return D3DERR_INVALIDCALL;
  }
  dst.Width = destW;
  dst.Height = destH;
  dst.Pitch = (unsigned)lr.Pitch;
  dst.Bits = lr.pBits;

  TexConvert::FSource src;
  src.Format = selected.pf;
  src.Width = selected.w;
  src.Height = selected.h;
  src.Pitch = TexConvert::RowPitch(selected.pf, selected.w);
  if (selected.bits.size() < (size_t)src.Pitch * (size_t)selected.h &&
      selected.h > 0 && selected.bits.size() < (size_t)src.Pitch) {
    const HRESULT unlock_hr = unlock_surface_checked(surface);
    if (unlock_hr != 0) return unlock_hr;
    return D3DERR_INVALIDCALL;
  }
  src.Bits = selected.bits.data();
  src.PaletteRgb = selected.palette_rgb.empty() ? nullptr : selected.palette_rgb.data();

  TexConvert::EResult res = TexConvert::Load(dst, src);
  const HRESULT unlock_hr = unlock_surface_checked(surface);
  if (unlock_hr != 0) return unlock_hr;
  if (res == TexConvert::EResult::Failed)
    return D3DERR_INVALIDCALL;
  (void)color_key;
  return hr;
}

// ---------------------------------------------------------------------------
// Error string table (D3DXGetErrorStringA).
// ---------------------------------------------------------------------------
static const char* hr_name(HRESULT hr) {
  const uint32_t v = (uint32_t)hr;
  if (v == 0)
    return "success";
  if (v == (uint32_t)D3DERR_INVALIDCALL)
    return "invalid call";
  if (v == (uint32_t)D3DERR_NOTFOUND)
    return "not found";
  if (v == (uint32_t)D3DERR_NOTAVAILABLE)
    return "not available";
  if (v == 0x80004001u) // E_NOTIMPL (COM, documented)
    return "not implemented";
  if (v == 0x80004005u) // E_FAIL (COM, documented; RP8's E_FAIL)
    return "failure";
  if (v == (uint32_t)E_OUTOFMEMORY) // 0x8007000e: E_OUTOFMEMORY (actual COM HRESULT)
    return "out of memory";
  return nullptr;
}

} // anonymous namespace

// ---------------------------------------------------------------------------
// Public D3DX8 boundary (native cdecl, C linkage) — the exact subset declared in
// d3dx8tex.h.
// ---------------------------------------------------------------------------
extern "C" {

HRESULT D3DXGetErrorStringA(HRESULT result, LPSTR buffer, DWORD capacity) {
  if (!buffer || capacity == 0)
    return D3DERR_INVALIDCALL;
  const char* name = hr_name(result);
  if (name) {
    std::strncpy(buffer, name, capacity - 1);
    buffer[capacity - 1] = '\0';
  } else {
    char tmp[64];
    std::snprintf(tmp, sizeof(tmp), "unknown hr 0x%08x", (unsigned)result);
    std::strncpy(buffer, tmp, capacity - 1);
    buffer[capacity - 1] = '\0';
  }
  return 0;
}

HRESULT D3DXGetImageInfoFromFileInMemory(const void* source, UINT bytes,
                                         D3DXIMAGE_INFO* info) {
  if (!info || !source)
    return D3DERR_INVALIDCALL;
  ImageData img;
  if (!decode_image(source, bytes, img))
    return D3DERR_NOTAVAILABLE;
  fill_image_info(img, info);
  return 0;
}

HRESULT D3DXLoadSurfaceFromMemory(IDirect3DSurface8* destination, const PALETTEENTRY* destinationPalette,
                                   const RECT* destinationRect, const void* source,
                                   D3DFORMAT format, UINT pitch,
                                   const PALETTEENTRY* sourcePalette, const RECT* sourceRect,
                                   DWORD filter, D3DCOLOR colorKey) {
  if (!destination || !source)
    return D3DERR_INVALIDCALL;
  if (!supported_filter(filter))
    return D3DERR_NOTAVAILABLE;
  (void)destinationPalette;
  if (!sourceRect)
    return D3DERR_INVALIDCALL;

  ImageData selected;
  HRESULT hr = build_selected_memory_image(source, format, pitch, sourceRect, selected,
                                           std::numeric_limits<size_t>::max());
  if (hr < 0)
    return hr;
  if (selected.pf == TexConvert::kP8 && sourcePalette) {
    selected.palette_rgb.resize(3 * 256);
    for (unsigned i = 0; i < 256; ++i) {
      selected.palette_rgb[i * 3 + 0] = sourcePalette[i].peRed;
      selected.palette_rgb[i * 3 + 1] = sourcePalette[i].peGreen;
      selected.palette_rgb[i * 3 + 2] = sourcePalette[i].peBlue;
    }
  }

  if (colorKey) {
    const HRESULT key_hr = apply_selected_color_key(selected, colorKey);
    if (key_hr < 0)
      return key_hr;
  }

  RECT dr{};
  unsigned destW = 0, destH = 0;
  hr = get_surface_rect(destination, destinationRect, &dr, &destW, &destH);
  if (hr < 0)
    return hr;

  ImageData final;
  hr = apply_d3dx_filter_to_selected(selected, nullptr, destW, destH, filter, final);
  if (hr < 0)
    return hr;
  return convert_selected_image_into_surface(destination, &dr, final, colorKey);
}

HRESULT D3DXLoadSurfaceFromSurface(IDirect3DSurface8* destination, const PALETTEENTRY* destinationPalette,
                                    const RECT* destinationRect, IDirect3DSurface8* source,
                                    const PALETTEENTRY* sourcePalette, const RECT* sourceRect,
                                    DWORD filter, D3DCOLOR colorKey) {
  if (!destination || !source)
    return D3DERR_INVALIDCALL;
  if (!supported_filter(filter))
    return D3DERR_NOTAVAILABLE;
  (void)destinationPalette;
  (void)sourcePalette;

  D3DSURFACE_DESC src_desc{};
  HRESULT hr = source->GetDesc(&src_desc);
  if (hr < 0)
    return hr;
  RECT full{0, 0, (LONG)src_desc.Width, (LONG)src_desc.Height};
  const RECT sr = sourceRect ? *sourceRect : full;
  std::vector<uint8_t> bits;
  size_t payload_pitch = 0;
  hr = read_surface(source, &sr, bits, &payload_pitch, nullptr);
  if (hr < 0)
    return hr;

  ImageData selected;
  selected.pf = pf_for_d3d(src_desc.Format);
  if (selected.pf == 0)
    return D3DERR_NOTAVAILABLE;
  selected.w = (unsigned)(sr.right - sr.left);
  selected.h = (unsigned)(sr.bottom - sr.top);
  if (selected.w == 0 || selected.h == 0 || bits.empty())
    return D3DERR_INVALIDCALL;
  selected.mips = 1;
  selected.cube = false;
  selected.file_format = D3DXIFF_DDS;
  selected.bits = std::move(bits);

  if (colorKey) {
    const HRESULT key_hr = apply_selected_color_key(selected, colorKey);
    if (key_hr < 0)
      return key_hr;
  }

  RECT dr{};
  unsigned destW = 0, destH = 0;
  hr = get_surface_rect(destination, destinationRect, &dr, &destW, &destH);
  if (hr < 0)
    return hr;

  ImageData final;
  hr = apply_d3dx_filter_to_selected(selected, nullptr, destW, destH, filter, final);
  if (hr < 0)
    return hr;
  return convert_selected_image_into_surface(destination, &dr, final, colorKey);
}

HRESULT D3DXLoadSurfaceFromFileInMemory(IDirect3DSurface8* destination, const PALETTEENTRY* palette,
                                        const RECT* destinationRect, const void* source,
                                        UINT bytes, const RECT* sourceRect,
                                        DWORD filter, D3DCOLOR colorKey,
                                        D3DXIMAGE_INFO* info) {
  if (!destination || !source)
    return D3DERR_INVALIDCALL;
  if (!supported_filter(filter))
    return D3DERR_NOTAVAILABLE;
  (void)palette;

  ImageData decoded;
  if (!decode_image(source, bytes, decoded))
    return D3DERR_NOTAVAILABLE;
  if (info)
    fill_image_info(decoded, info);
  if (decoded.cube)
    return D3DERR_NOTAVAILABLE;

  ImageData selected;
  const HRESULT crop_hr = crop_decoded_image(decoded, sourceRect, selected);
  if (crop_hr < 0)
    return crop_hr;
  if (selected.w == 0 || selected.h == 0 || selected.bits.empty())
    return D3DERR_INVALIDCALL;

  if (colorKey) {
    const HRESULT key_hr = apply_selected_color_key(selected, colorKey);
    if (key_hr < 0)
      return key_hr;
  }

  RECT dr{};
  unsigned destW = 0, destH = 0;
  const HRESULT rect_hr = get_surface_rect(destination, destinationRect, &dr, &destW, &destH);
  if (rect_hr < 0)
    return rect_hr;

  ImageData final;
  const HRESULT filter_hr = apply_d3dx_filter_to_selected(selected, nullptr, destW, destH, filter, final);
  if (filter_hr < 0)
    return filter_hr;
  return convert_selected_image_into_surface(destination, &dr, final, colorKey);
}

static HRESULT write_std_dds(FILE* f, const RECT* r,
                             const std::vector<uint8_t>& bits, size_t pitch,
                             const DdsFormat& fmt, uint32_t data_bytes, uint32_t mip_count) {
  std::vector<uint8_t> hdr(128, 0);
  hdr[0] = 'D';
  hdr[1] = 'D';
  hdr[2] = 'S';
  hdr[3] = ' ';
  wr32le(hdr, 4, 124);
  uint32_t flags = 0x1u | 0x2u | 0x4u | 0x1000u;
  if (fmt.ddspf_flags & 0x1u)
    flags |= 0x100u;
  if (fmt.compressed)
    flags |= 0x80000u;
  if (mip_count > 1)
    flags |= 0x20000u;
  wr32le(hdr, 8, flags);
  const uint32_t w = (uint32_t)(r->right - r->left);
  const uint32_t h = (uint32_t)(r->bottom - r->top);
  wr32le(hdr, 12, h);
  wr32le(hdr, 16, w);
  wr32le(hdr, 20, fmt.compressed ? data_bytes : 0);
  wr32le(hdr, 24, 0);
  wr32le(hdr, 28, mip_count);
  wr32le(hdr, 76, 32);
  wr32le(hdr, 80, fmt.ddspf_flags);
  wr32le(hdr, 84, fmt.fourcc);
  wr32le(hdr, 88, fmt.bits);
  wr32le(hdr, 92, fmt.r_mask);
  wr32le(hdr, 96, fmt.g_mask);
  wr32le(hdr, 100, fmt.b_mask);
  wr32le(hdr, 104, fmt.a_mask);
  wr32le(hdr, 108, 0x1000u);
  wr32le(hdr, 112, 0);
  wr32le(hdr, 116, 0);
  wr32le(hdr, 120, 0);
  wr32le(hdr, 124, 0);
  if (std::fwrite(hdr.data(), 1, hdr.size(), f) != hdr.size())
    return D3DERR_NOTFOUND;
  const bool compressed = fmt.compressed;
  const unsigned rows = compressed ? TexConvert::RowCount(fmt.pf, h) : h;
  const size_t row = (size_t)TexConvert::RowPitch(fmt.pf, w);
  if (bits.size() < (size_t)pitch * rows || row == 0)
    return D3DERR_NOTFOUND;
  for (unsigned y = 0; y < rows; ++y) {
    if (std::fwrite(bits.data() + (size_t)y * pitch, 1, row, f) != row)
      return D3DERR_NOTFOUND;
  }
  return 0;
}

HRESULT D3DXSaveSurfaceToFileA(const char* filename, D3DXIMAGE_FILEFORMAT format,
                               IDirect3DSurface8* surface, const PALETTEENTRY* palette,
                               const RECT* sourceRect) {
  if (!filename || !surface)
    return D3DERR_INVALIDCALL;
  (void)palette;
  RECT full{};
  unsigned w = 0, h = 0;
  HRESULT hr = get_surface_rect(surface, sourceRect, &full, &w, &h);
  if (hr < 0)
    return hr;
  D3DSURFACE_DESC desc{};
  hr = surface->GetDesc(&desc);
  if (hr < 0)
    return hr;
  std::vector<uint8_t> bits;
  size_t pitch = 0;
  hr = read_surface(surface, &full, bits, &pitch, nullptr);
  if (hr < 0)
    return hr;

  if (format == D3DXIFF_PNG || format == D3DXIFF_JPG) {
    if (desc.Format != D3DFMT_A8R8G8B8)
      return D3DERR_NOTAVAILABLE;
    return save_ready_surface(filename, format == D3DXIFF_PNG, w, h, bits, pitch);
  }

  FILE* f = fopen(filename, "wb");
  if (!f)
    return D3DERR_NOTFOUND;
  bool ok = true;
  switch (format) {
  case D3DXIFF_BMP:
  case D3DXIFF_DIB: {
    const bool bpp32 = desc.Format == D3DFMT_A8R8G8B8;
    const bool bpp24 = desc.Format == D3DFMT_R8G8B8;
    if (!bpp32 && !bpp24) {
      ok = false;
      break;
    }
    const unsigned bpp = bpp32 ? 32u : 24u;
    const size_t stride = ((size_t)w * bpp + 31u) / 32u * 4u;
    std::vector<uint8_t> img(stride * h, 0);
    for (unsigned y = 0; y < h; ++y) {
      const uint8_t* srow = &bits[(size_t)y * pitch];
      uint8_t* drow = &img[(size_t)(h - 1 - y) * stride];
      if (bpp32) {
        std::memcpy(drow, srow, (size_t)w * 4);
      } else {
        for (unsigned x = 0; x < w; ++x) {
          drow[x * 3 + 0] = srow[x * 3 + 0];
          drow[x * 3 + 1] = srow[x * 3 + 1];
          drow[x * 3 + 2] = srow[x * 3 + 2];
        }
      }
    }
    std::vector<uint8_t> out(54 + img.size(), 0);
    out[0] = 'B';
    out[1] = 'M';
    wr32le(out, 2, (uint32_t)out.size());
    wr32le(out, 10, 54);
    wr32le(out, 14, 40);
    wr32le(out, 18, w);
    wr32le(out, 22, h);
    wr16le(out, 26, 1);
    wr16le(out, 28, (uint16_t)bpp);
    wr32le(out, 30, 0);
    wr32le(out, 34, (uint32_t)img.size());
    wr32le(out, 46, 0);
    std::memcpy(&out[54], img.data(), img.size());
    ok = std::fwrite(out.data(), 1, out.size(), f) == out.size();
    break;
  }
  case D3DXIFF_TGA: {
    if (desc.Format != D3DFMT_A8R8G8B8) {
      ok = false;
      break;
    }
    std::vector<uint8_t> hdr(18, 0);
    hdr[0] = 0;
    hdr[1] = 0;
    hdr[2] = 2;
    hdr[12] = (uint8_t)w;
    hdr[13] = (uint8_t)(w >> 8);
    hdr[14] = (uint8_t)h;
    hdr[15] = (uint8_t)(h >> 8);
    hdr[16] = 32;
    hdr[17] = 8;
    ok = std::fwrite(hdr.data(), 1, hdr.size(), f) == hdr.size();
    if (ok) {
      std::vector<uint8_t> row((size_t)w * 4);
      for (unsigned y = h; y-- > 0;) {
        for (unsigned x = 0; x < w; ++x) {
          row[x * 4 + 0] = bits[(size_t)y * pitch + x * 4 + 0];
          row[x * 4 + 1] = bits[(size_t)y * pitch + x * 4 + 1];
          row[x * 4 + 2] = bits[(size_t)y * pitch + x * 4 + 2];
          row[x * 4 + 3] = bits[(size_t)y * pitch + x * 4 + 3];
        }
        ok = ok && std::fwrite(row.data(), 1, row.size(), f) == row.size();
      }
    }
    break;
  }
  case D3DXIFF_PPM: {
    if (desc.Format != D3DFMT_A8R8G8B8) {
      ok = false;
      break;
    }
    char hdr[64];
    const int len = std::snprintf(hdr, sizeof(hdr), "P6\n%u %u\n255\n", w, h);
    ok = std::fwrite(hdr, 1, (size_t)len, f) == (size_t)len;
    if (ok) {
      std::vector<uint8_t> row((size_t)w * 3);
      for (unsigned y = 0; y < h && ok; ++y) {
        for (unsigned x = 0; x < w; ++x) {
          row[x * 3 + 0] = bits[(size_t)y * pitch + x * 4 + 2];
          row[x * 3 + 1] = bits[(size_t)y * pitch + x * 4 + 1];
          row[x * 3 + 2] = bits[(size_t)y * pitch + x * 4 + 0];
        }
        ok = ok && std::fwrite(row.data(), 1, row.size(), f) == row.size();
      }
    }
    break;
  }
  case D3DXIFF_DDS: {
    const unsigned pf = pf_for_d3d(desc.Format);
    DdsFormat fmt{};
    if (pf == TexConvert::kDxt1) {
      fmt.ok = true;
      fmt.pf = pf;
      fmt.compressed = true;
      fmt.block_bytes = 8;
      fmt.ddspf_flags = 0x4u;
      fmt.fourcc = fourcc_from_ascii("DXT1");
    } else if (pf == TexConvert::kDxt2) {
      fmt.ok = true;
      fmt.pf = pf;
      fmt.compressed = true;
      fmt.block_bytes = 16;
      fmt.ddspf_flags = 0x4u;
      fmt.fourcc = fourcc_from_ascii("DXT2");
    } else if (pf == TexConvert::kDxt3) {
      fmt.ok = true;
      fmt.pf = pf;
      fmt.compressed = true;
      fmt.block_bytes = 16;
      fmt.ddspf_flags = 0x4u;
      fmt.fourcc = fourcc_from_ascii("DXT3");
    } else if (pf == TexConvert::kDxt4) {
      fmt.ok = true;
      fmt.pf = pf;
      fmt.compressed = true;
      fmt.block_bytes = 16;
      fmt.ddspf_flags = 0x4u;
      fmt.fourcc = fourcc_from_ascii("DXT4");
    } else if (pf == TexConvert::kDxt5) {
      fmt.ok = true;
      fmt.pf = pf;
      fmt.compressed = true;
      fmt.block_bytes = 16;
      fmt.ddspf_flags = 0x4u;
      fmt.fourcc = fourcc_from_ascii("DXT5");
    } else if (desc.Format == D3DFMT_A8R8G8B8) {
      fmt.ok = true;
      fmt.pf = pf;
      fmt.ddspf_flags = 0x41u;
      fmt.bits = 32;
      fmt.r_mask = 0x00ff0000u;
      fmt.g_mask = 0x0000ff00u;
      fmt.b_mask = 0x000000ffu;
      fmt.a_mask = 0xff000000u;
    } else if (desc.Format == D3DFMT_R8G8B8) {
      fmt.ok = true;
      fmt.pf = pf;
      fmt.ddspf_flags = 0x40u;
      fmt.bits = 24;
      fmt.r_mask = 0x00ff0000u;
      fmt.g_mask = 0x0000ff00u;
      fmt.b_mask = 0x000000ffu;
      fmt.a_mask = 0;
    } else if (desc.Format == D3DFMT_R5G6B5) {
      fmt.ok = true;
      fmt.pf = pf;
      fmt.ddspf_flags = 0x40u;
      fmt.bits = 16;
      fmt.r_mask = 0x0000f800u;
      fmt.g_mask = 0x000007e0u;
      fmt.b_mask = 0x0000001fu;
      fmt.a_mask = 0;
    } else if (desc.Format == D3DFMT_A1R5G5B5) {
      fmt.ok = true;
      fmt.pf = pf;
      fmt.ddspf_flags = 0x41u;
      fmt.bits = 16;
      fmt.r_mask = 0x00007c00u;
      fmt.g_mask = 0x000003e0u;
      fmt.b_mask = 0x0000001fu;
      fmt.a_mask = 0x00008000u;
    } else if (desc.Format == D3DFMT_A4R4G4B4) {
      fmt.ok = true;
      fmt.pf = pf;
      fmt.ddspf_flags = 0x41u;
      fmt.bits = 16;
      fmt.r_mask = 0x00000f00u;
      fmt.g_mask = 0x000000f0u;
      fmt.b_mask = 0x0000000fu;
      fmt.a_mask = 0x0000f000u;
    } else {
      ok = false;
    }
    if (!ok)
      break;
    const size_t row = (size_t)TexConvert::RowPitch(fmt.pf, w);
    const unsigned rows = fmt.compressed ? TexConvert::RowCount(fmt.pf, h) : h;
    const uint32_t data_bytes = (uint32_t)(row * rows);
    ok = (write_std_dds(f, &full, bits, pitch, fmt, data_bytes, 1) == 0);
    break;
  }
  case D3DXIFF_PNG:
  case D3DXIFF_JPG:
  default:
    ok = false; // codecs outside the bounded native subset fail explicitly
    break;
  }
  const int rc = fclose(f);
  (void)rc;
  if (!ok)
    return D3DERR_NOTAVAILABLE;
  return 0;
}

static bool convert_rgb_mips_to_rgba(ImageData& img) {
  for (unsigned level = 0; level < img.mips; ++level) {
    const unsigned level_w = std::max(1u, img.w >> level);
    const unsigned level_h = std::max(1u, img.h >> level);
    const size_t src_pitch = TexConvert::RowPitch(TexConvert::kR8G8B8, level_w);
    const size_t src_bytes = (size_t)level_w * (size_t)level_h * 3u;
    if (img.mip_bits[level].size() < src_bytes)
      return false;
    std::vector<uint8_t> dst;
    dst.assign((size_t)level_w * (size_t)level_h * 4u, 0u);
    const uint8_t* src = img.mip_bits[level].data();
    for (unsigned y = 0; y < level_h; ++y) {
      const uint8_t* s = src + (size_t)y * src_pitch;
      uint8_t* d = dst.data() + (size_t)y * (size_t)level_w * 4u;
      for (unsigned x = 0; x < level_w; ++x) {
        d[x * 4u + 0u] = s[x * 3u + 0u];
        d[x * 4u + 1u] = s[x * 3u + 1u];
        d[x * 4u + 2u] = s[x * 3u + 2u];
        d[x * 4u + 3u] = 255u;
      }
    }
    img.mip_bits[level].swap(dst);
  }
  img.pf = TexConvert::kA8R8G8B8;
  return true;
}

HRESULT D3DXCreateTextureFromFileInMemory(IDirect3DDevice8* device, const void* source,
                                          UINT bytes, IDirect3DTexture8** texture) {
  if (!device || !source || !texture)
    return D3DERR_INVALIDCALL;
  ImageData img;
  if (!decode_image(source, bytes, img))
    return D3DERR_NOTAVAILABLE;
  if (img.cube)
    return D3DERR_NOTAVAILABLE;
  D3DFORMAT fmt = d3d_for_pf(img.pf);
  if (fmt == D3DFMT_UNKNOWN)
    return D3DERR_NOTAVAILABLE;
  if (img.mip_bits.size() < img.mips)
    return D3DERR_NOTAVAILABLE;

  IDirect3DTexture8* tex = nullptr;
  HRESULT hr = device->CreateTexture(img.w, img.h, img.mips, 0, fmt, D3DPOOL_MANAGED, &tex);
  if (hr < 0 || !tex) {
    if (hr < 0 && tex) {
      tex->Release();
      tex = nullptr;
    }
    const bool unsupported_source_format = hr < 0 && fmt == D3DFMT_R8G8B8;
    if (unsupported_source_format && convert_rgb_mips_to_rgba(img)) {
      fmt = D3DFMT_A8R8G8B8;
      hr = device->CreateTexture(img.w, img.h, img.mips, 0, fmt, D3DPOOL_MANAGED, &tex);
    }
  }
  if (hr < 0 || !tex)
    return hr < 0 ? hr : E_OUTOFMEMORY;

  for (unsigned level = 0; level < img.mips; ++level) {
    const RECT level_rect{0, 0, (LONG)std::max(1u, img.w >> level),
                          (LONG)std::max(1u, img.h >> level)};
    const UINT pitch = TexConvert::RowPitch(img.pf, level_rect.right);
    hr = write_texture_level(tex, level, &level_rect, img.mip_bits[level].data(),
                             img.mip_bits[level].size(), pitch);
    if (hr < 0) {
      tex->Release();
      return hr;
    }
  }
  *texture = tex;
  return 0;
}

HRESULT D3DXCreateCubeTextureFromFileInMemory(IDirect3DDevice8* device, const void* source,
                                              UINT bytes, IDirect3DCubeTexture8** texture) {
  if (!device || !source || !texture)
    return D3DERR_INVALIDCALL;
  ImageData img;
  if (!decode_image(source, bytes, img))
    return D3DERR_NOTAVAILABLE;
  if (!img.cube || img.w != img.h)
    return D3DERR_INVALIDCALL;
  const D3DFORMAT fmt = d3d_for_pf(img.pf);
  if (fmt == D3DFMT_UNKNOWN)
    return D3DERR_NOTAVAILABLE;
  if (img.cube_mips.size() != 6 || img.cube_mips[0].size() < img.mips)
    return D3DERR_NOTAVAILABLE;
  for (unsigned face = 0; face < 6; ++face)
    if (img.cube_mips[face].size() < img.mips)
      return D3DERR_NOTAVAILABLE;

  IDirect3DCubeTexture8* cube = nullptr;
  HRESULT hr = device->CreateCubeTexture(img.w, img.mips, 0, fmt, D3DPOOL_MANAGED, &cube);
  if (hr < 0 || !cube)
    return hr < 0 ? hr : E_OUTOFMEMORY;

  for (UINT face = 0; face < 6; ++face) {
    for (UINT level = 0; level < img.mips; ++level) {
      IDirect3DSurface8* surf = nullptr;
      hr = cube->GetCubeMapSurface((D3DCUBEMAP_FACES)face, level, &surf);
      if (hr < 0 || !surf) {
        cube->Release();
        return hr < 0 ? hr : E_OUTOFMEMORY;
      }
      const RECT level_rect{0, 0, (LONG)std::max(1u, img.w >> level),
                            (LONG)std::max(1u, img.h >> level)};
      const UINT pitch = TexConvert::RowPitch(img.pf, level_rect.right);
      hr = write_surface(surf, &level_rect, img.cube_mips[face][level].data(),
                         img.cube_mips[face][level].size(), pitch);
      surf->Release();
      if (hr < 0) {
        cube->Release();
        return hr;
      }
    }
  }
  *texture = cube;
  return 0;
}

} // extern "C"
