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
