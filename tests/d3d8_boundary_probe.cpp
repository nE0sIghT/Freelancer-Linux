// d3d8_boundary_probe.cpp -- compile/run probe of the D3D8 header boundary:
// our render/d3d8_min.h (unchanged) against the pinned upstream (MinGW-w64 via
// dxvk-native vendored) d3d8.h/d3d8types.h/d3d8caps.h plus the original macro
// glue. All layout asserts live in d3d8_min.h and stay active here.
#include "linux_port/win32_dx_macros.h"
#include <windows.h> // full facade before the LP64 HWND stand-in below
static_assert(sizeof(void*) == 4, "engine header bring-up targets actual i686");
#include "render/d3d8_min.h"
#include "d3dx8tex.h"
#include <cstdio>
#include <type_traits>
using NativeCreate8 = IDirect3D8* (*)(UINT);
static_assert(std::is_same<decltype(&Direct3DCreate8), NativeCreate8>::value,
              "DXVK Native factory uses the native C calling convention");
static_assert(std::is_same<FnDirect3DCreate8, NativeCreate8>::value, "native factory pointer ABI");
static_assert(D3DCREATE_HARDWARE_VERTEXPROCESSING == 0x40, "SDK hardware vertex flag");
static_assert(D3DCREATE_FPU_PRESERVE == 0x02, "SDK FPU preservation flag");
static_assert(sizeof(D3DCREATE_HARDWARE_VERTEXPROCESSING) == 4, "SDK flag remains a dword");
static_assert(static_cast<DWORD>(D3DERR_INVALIDCALL) == 0x8876086cu, "SDK HRESULT bits");
static_assert(D3DERR_INVALIDCALL < 0, "SDK failure HRESULT is signed");
struct alignas(8) AlignedEight { char bytes[8]; };
#include <pshpack4.h>
struct FirstPacked { char prefix; AlignedEight value; };
#include <poppack.h>
#include <pshpack4.h>
struct SecondPacked { char prefix; AlignedEight value; };
#include <poppack.h>
struct NaturalAlignment { char prefix; AlignedEight value; };
static_assert(offsetof(FirstPacked, value) == 4 && offsetof(SecondPacked, value) == 4,
              "SDK pack headers are repeatable");
static_assert(offsetof(NaturalAlignment, value) == 8, "SDK restores the caller's packing");
int main()
{
    std::printf("sizeof(D3DPRESENT_PARAMETERS)=0x%zX\n", sizeof(D3DPRESENT_PARAMETERS));
    std::printf("sizeof(D3DCAPS8)=0x%zX DevCaps=0x%zX RasterCaps=0x%zX TextureCaps=0x%zX MaxTextureWidth=0x%zX MaxTextureHeight=0x%zX\n",
        sizeof(D3DCAPS8), offsetof(D3DCAPS8, DevCaps), offsetof(D3DCAPS8, RasterCaps),
        offsetof(D3DCAPS8, TextureCaps), offsetof(D3DCAPS8, MaxTextureWidth),
        offsetof(D3DCAPS8, MaxTextureHeight));
    std::printf("DIRECT3D_VERSION=0x%x\n", DIRECT3D_VERSION);
    return 0;
}
