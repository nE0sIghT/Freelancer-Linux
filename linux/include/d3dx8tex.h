#pragma once

// Native declaration of the image metadata shared by IRPTexture and Shading.
// Function implementations belong to the separately verified D3DX adapter.
// Reference: Microsoft D3DXIMAGE_INFO / D3DXIMAGE_FILEFORMAT API documentation.
#include "render/d3d8_min.h"

enum D3DXIMAGE_FILEFORMAT
{
    D3DXIFF_BMP = 0, D3DXIFF_JPG = 1, D3DXIFF_TGA = 2,
    D3DXIFF_PNG = 3, D3DXIFF_DDS = 4, D3DXIFF_PPM = 5,
    D3DXIFF_DIB = 6, D3DXIFF_FORCE_DWORD = 0x7fffffff
};

struct _D3DXIMAGE_INFO
{
    UINT Width;
    UINT Height;
    UINT Depth;
    UINT MipLevels;
    D3DFORMAT Format;
    D3DRESOURCETYPE ResourceType;
    D3DXIMAGE_FILEFORMAT ImageFileFormat;
};
using D3DXIMAGE_INFO = _D3DXIMAGE_INFO;
static_assert(sizeof(D3DXIMAGE_INFO) == 28, "shared image metadata layout");
static_assert(offsetof(D3DXIMAGE_INFO, Format) == 16, "image format offset");
static_assert(offsetof(D3DXIMAGE_INFO, ImageFileFormat) == 24, "file format offset");

// Native adapter entry points use native C linkage consistently on i686.
// Windows keeps its SDK declarations and stdcall D3DX implementation.
constexpr DWORD D3DX_FILTER_NONE = 1;
constexpr DWORD D3DX_FILTER_POINT = 2;
constexpr DWORD D3DX_FILTER_LINEAR = 3;
constexpr DWORD D3DX_FILTER_TRIANGLE = 4;
extern "C" {
HRESULT D3DXGetErrorStringA(HRESULT result, LPSTR buffer, DWORD capacity);
HRESULT D3DXGetImageInfoFromFileInMemory(const void* source, UINT bytes, D3DXIMAGE_INFO* info);
HRESULT D3DXLoadSurfaceFromMemory(IDirect3DSurface8* destination, const PALETTEENTRY* destinationPalette,
    const RECT* destinationRect, const void* source, D3DFORMAT format, UINT pitch,
    const PALETTEENTRY* sourcePalette, const RECT* sourceRect, DWORD filter, D3DCOLOR colorKey);
HRESULT D3DXLoadSurfaceFromSurface(IDirect3DSurface8* destination, const PALETTEENTRY* destinationPalette,
    const RECT* destinationRect, IDirect3DSurface8* source, const PALETTEENTRY* sourcePalette,
    const RECT* sourceRect, DWORD filter, D3DCOLOR colorKey);
HRESULT D3DXLoadSurfaceFromFileInMemory(IDirect3DSurface8* destination, const PALETTEENTRY* palette,
    const RECT* destinationRect, const void* source, UINT bytes, const RECT* sourceRect,
    DWORD filter, D3DCOLOR colorKey, D3DXIMAGE_INFO* info);
HRESULT D3DXSaveSurfaceToFileA(const char* filename, D3DXIMAGE_FILEFORMAT format,
    IDirect3DSurface8* source, const PALETTEENTRY* palette, const RECT* sourceRect);
HRESULT D3DXCreateTextureFromFileInMemory(IDirect3DDevice8* device, const void* source,
    UINT bytes, IDirect3DTexture8** texture);
HRESULT D3DXCreateCubeTextureFromFileInMemory(IDirect3DDevice8* device, const void* source,
    UINT bytes, IDirect3DCubeTexture8** texture);
}
