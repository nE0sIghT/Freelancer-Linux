// Independent CPU fixtures for the D3DX main-contracts boundary.
// It links the production D3DX8 adapter object and the production TexConvert object.
// It deliberately uses a null destination surface for load contracts so it can be
// sanitized without a GPU/DXVK backend.  The GPU fixture covers real device upload,
// readback, DDS save and reload.

#include "linux_port/win32_compat.h"
#include "d3dx8tex.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

static int failures = 0;
#define CHECK(cond, tag)                                                   \
  do {                                                                    \
    if (!(cond)) {                                                        \
      ++failures;                                                         \
      std::printf("FAIL %s\n", tag);                                      \
    } else {                                                              \
      std::printf("OK %s\n", tag);                                        \
    }                                                                     \
  } while (false)

static void put_le32(std::vector<uint8_t>& v, std::size_t off, std::uint32_t val) {
  for (unsigned i = 0; i < 4u; ++i)
    v[off + i] = (std::uint8_t)(val >> (8u * i));
}

static std::vector<std::uint8_t> make_dds_16(std::uint32_t w,
                                             std::uint32_t h,
                                             std::uint32_t flags,
                                             std::uint32_t bits,
                                             std::uint32_t r_mask,
                                             std::uint32_t g_mask,
                                             std::uint32_t b_mask,
                                             std::uint32_t a_mask) {
  std::vector<uint8_t> d(128u + (std::size_t)w * (std::size_t)h * 2u, 0);
  d[0] = 'D';
  d[1] = 'D';
  d[2] = 'S';
  d[3] = ' ';
  put_le32(d, 4u, 124u);
  put_le32(d, 8u, 0x100fu);
  put_le32(d, 12u, h);
  put_le32(d, 16u, w);
  put_le32(d, 20u, 1u);
  put_le32(d, 24u, 0u);
  put_le32(d, 28u, 1u);
  put_le32(d, 76u, 32u);
  put_le32(d, 80u, flags);
  put_le32(d, 84u, 0u);
  put_le32(d, 88u, bits);
  put_le32(d, 92u, r_mask);
  put_le32(d, 96u, g_mask);
  put_le32(d, 100u, b_mask);
  put_le32(d, 104u, a_mask);
  put_le32(d, 108u, 0x1000u);
  put_le32(d, 112u, 0u);
  return d;
}

int main() {
  D3DXIMAGE_INFO info{};
  HRESULT hr = 0;

  // A4R4G4B4: standard DirectXTex masks accepted.  Rotated masks must not masquerade.
  {
    const std::uint32_t r = 0x00000f00u;
    const std::uint32_t g = 0x000000f0u;
    const std::uint32_t b = 0x0000000fu;
    const std::uint32_t a = 0x0000f000u;
    auto ok = make_dds_16(2u, 2u, 0x41u, 16u, r, g, b, a);
    info = D3DXIMAGE_INFO{};
    hr = D3DXGetImageInfoFromFileInMemory(ok.data(), (UINT)ok.size(), &info);
    CHECK(hr == 0 && info.Format == D3DFMT_A4R4G4B4 && info.Width == 2u && info.Height == 2u,
          "info-a4r4g4b4-standard");

    auto rotated = ok;
    put_le32(rotated, 92u, a);
    put_le32(rotated, 96u, r);
    put_le32(rotated, 100u, g);
    put_le32(rotated, 104u, b);
    info = D3DXIMAGE_INFO{};
    hr = D3DXGetImageInfoFromFileInMemory(rotated.data(), (UINT)rotated.size(), &info);
    CHECK(hr == D3DERR_NOTAVAILABLE || info.Format != D3DFMT_A4R4G4B4,
          "reject-a4r4g4b4-rotated-masks");
  }

  // A1R5G5B5: standard masks accepted, wrong alpha placement rejected.
  {
    const std::uint32_t r = 0x00007c00u;
    const std::uint32_t g = 0x000003e0u;
    const std::uint32_t b = 0x0000001fu;
    const std::uint32_t a = 0x00008000u;
    auto ok = make_dds_16(2u, 2u, 0x41u, 16u, r, g, b, a);
    info = D3DXIMAGE_INFO{};
    hr = D3DXGetImageInfoFromFileInMemory(ok.data(), (UINT)ok.size(), &info);
    CHECK(hr == 0 && info.Format == D3DFMT_A1R5G5B5 && info.Width == 2u && info.Height == 2u,
          "info-a1r5g5b5-standard");

    auto wrong = ok;
    put_le32(wrong, 92u, r);
    put_le32(wrong, 96u, g);
    put_le32(wrong, 100u, b);
    put_le32(wrong, 104u, 0x00007fffu);
    info = D3DXIMAGE_INFO{};
    hr = D3DXGetImageInfoFromFileInMemory(wrong.data(), (UINT)wrong.size(), &info);
    CHECK(hr == D3DERR_NOTAVAILABLE || info.Format != D3DFMT_A1R5G5B5,
          "reject-a1r5g5b5-wrong-alpha-mask");
  }

  // R5G6B5: standard masks accepted, alpha-bearing variant rejected as R5G6B5.
  {
    const std::uint32_t r = 0x0000f800u;
    const std::uint32_t g = 0x000007e0u;
    const std::uint32_t b = 0x0000001fu;
    auto ok = make_dds_16(2u, 2u, 0x40u, 16u, r, g, b, 0u);
    info = D3DXIMAGE_INFO{};
    hr = D3DXGetImageInfoFromFileInMemory(ok.data(), (UINT)ok.size(), &info);
    CHECK(hr == 0 && info.Format == D3DFMT_R5G6B5 && info.Width == 2u && info.Height == 2u,
          "info-r5g6b5-standard");

    auto with_alpha = ok;
    put_le32(with_alpha, 80u, 0x41u);
    put_le32(with_alpha, 104u, 0x00000001u);
    info = D3DXIMAGE_INFO{};
    hr = D3DXGetImageInfoFromFileInMemory(with_alpha.data(), (UINT)with_alpha.size(), &info);
    CHECK(hr == D3DERR_NOTAVAILABLE || info.Format != D3DFMT_R5G6B5,
          "reject-r5g6b5-alpha-pixel-flag");
  }

  // Padded/off-origin 16-bit memory selection must stay bounds-clean even when the
  // destination surface is null.  These calls are required to fail explicitly, but
  // must not crash or silently succeed.
  {
    std::vector<std::uint16_t> src;
    for (unsigned y = 0; y < 4u; ++y)
      for (unsigned x = 0; x < 4u; ++x)
        src.push_back((std::uint16_t)(0x8000u | (x << 8u) | (y << 4u) | ((x + y) & 0xfu)));
    RECT sr{1u, 1u, 3u, 3u};
    hr = D3DXLoadSurfaceFromMemory(nullptr, nullptr, nullptr, src.data(), D3DFMT_A1R5G5B5,
                                   8u, nullptr, &sr, D3DX_FILTER_NONE, 0);
    CHECK(hr == D3DERR_INVALIDCALL, "null-dest-a1r5g5b5-off-origin-padded");

    hr = D3DXLoadSurfaceFromMemory(nullptr, nullptr, nullptr, src.data(), D3DFMT_A4R4G4B4,
                                   8u, nullptr, &sr, D3DX_FILTER_NONE, 0);
    CHECK(hr == D3DERR_INVALIDCALL, "null-dest-a4r4g4b4-off-origin-padded");

    hr = D3DXLoadSurfaceFromMemory(nullptr, nullptr, nullptr, src.data(), D3DFMT_R5G6B5,
                                   8u, nullptr, &sr, D3DX_FILTER_NONE, 0);
    CHECK(hr == D3DERR_INVALIDCALL, "null-dest-r5g6b5-off-origin-padded");
  }

  // Error string / HRESULT contract.
  {
    char buf[0x80]{};
    hr = D3DXGetErrorStringA(0, buf, sizeof(buf));
    CHECK(hr == 0 && std::strcmp(buf, "success") == 0, "error-string-success");

    hr = D3DXGetErrorStringA(D3DERR_NOTFOUND, buf, sizeof(buf));
    CHECK(hr == 0 && std::strcmp(buf, "not found") == 0, "error-string-not-found");

    hr = D3DXGetErrorStringA(E_OUTOFMEMORY, buf, sizeof(buf));
    CHECK(hr == 0 && std::strcmp(buf, "out of memory") == 0, "error-string-e-outofmemory");

    hr = D3DXGetErrorStringA((HRESULT)0x80070002u, buf, sizeof(buf));
    CHECK(hr == 0 && std::strcmp(buf, "unknown hr 0x80070002") == 0,
          "error-string-0x80070002-is-not-oom");
  }

  return failures == 0 ? 0 : 8;
}
