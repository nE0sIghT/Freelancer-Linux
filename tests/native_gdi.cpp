#include "linux_port/windows.h"
#include "common_text.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <string>
#include <vector>
#include <unistd.h>

static int Checks, Failures;
#define CHECK(expr) do { ++Checks; if (!(expr)) { \
    std::fprintf(stderr, "line %d: %s\n", __LINE__, #expr); ++Failures; } } while (0)
static std::vector<unsigned char> Pixels(HDC dc, HBITMAP bitmap, int width, int height, unsigned bits = 32)
{
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biHeight = -height;
    info.bmiHeader.biWidth = width;
    info.bmiHeader.biBitCount = bits;
    const unsigned stride = ((width*bits+31)/32)*4;
    std::vector<unsigned char> out(stride*height);
    CHECK(GetDIBits(dc,bitmap,0,height,out.data(),&info,DIB_RGB_COLORS) == height);
    return out;
}
static bool Ink(const std::vector<unsigned char>& pixels)
{
    return std::any_of(pixels.begin(),pixels.end(),[](auto value) { return value != 0; });
}
int main()
{
    HDC dc = CreateCompatibleDC(nullptr);
    CHECK(dc);
    if (!dc) return 1;
    HBITMAP bitmap = CreateCompatibleBitmap(dc,128,64);
    CHECK(bitmap);
    const auto oldBitmap = SelectObject(dc,bitmap);
    CHECK(oldBitmap);
    LOGFONTA description{};
    description.lfHeight = -24;
    description.lfWeight = 400;
    std::strcpy(description.lfFaceName,"DejaVu Sans");
    HFONT font = CreateFontIndirectA(&description);
    CHECK(font);
    const auto oldFont = SelectObject(dc,font);
    CHECK(oldFont);
    TEXTMETRICA metrics{};
    CHECK(GetTextMetricsA(dc,&metrics));
    CHECK(metrics.tmHeight > 20 && metrics.tmAscent > 0 && metrics.tmDescent >= 0);
    SIZE wide{}, narrow{}, total{};
    CHECK(GetTextExtentPoint32W(dc,L"WW",2,&wide));
    CHECK(GetTextExtentPoint32W(dc,L"ii",2,&narrow));
    CHECK(wide.cx > narrow.cx && narrow.cx > 0 && wide.cy == metrics.tmHeight);
    int advances[3] = {}, fit = -1;
    CHECK(GetTextExtentExPointW(dc,L"WWW",3,wide.cx,&fit,advances,&total));
    CHECK(fit == 2 && advances[0] > 0 && advances[1] == wide.cx && advances[2] == total.cx);
    CHECK(!DeleteObject(font)); // Selected objects retain their lifetime.
    CHECK(!DeleteObject(bitmap));
    HDC second = CreateCompatibleDC(dc);
    CHECK(second);
    CHECK(!SelectObject(second,bitmap)); // One mutable bitmap cannot be selected twice.
    CHECK(DeleteDC(second));
    CHECK(SetBkMode(dc,TRANSPARENT) == OPAQUE);
    SetTextColor(dc,RGB(255,255,255));
    CHECK(ExtTextOutW(dc,0,0,0,nullptr,L"Freelancer",10,nullptr));
    const auto ink = Pixels(dc,bitmap,128,64);
    CHECK(Ink(ink));
    CHECK(Ink(Pixels(dc,bitmap,128,64,16))); // Actual client atlas requests RGB555.
    RECT cacheSurface{0,0,128,64};
    HBRUSH cacheBlack = CreateSolidBrush(RGB(0,0,0));
    CHECK(cacheBlack);
    CHECK(FillRect(dc,&cacheSurface,cacheBlack));
    CHECK(ExtTextOutW(dc,0,0,0,nullptr,L"Freelancer",10,nullptr));
    CHECK(Pixels(dc,bitmap,128,64) == ink); // Cached raster is bit-identical.
    CHECK(FillRect(dc,&cacheSurface,cacheBlack));
    CHECK(ExtTextOutW(dc,-10000,-10000,0,nullptr,L"Freelancer",10,nullptr));
    CHECK(!Ink(Pixels(dc,bitmap,128,64))); // Fully clipped cached glyphs stay out.
    CHECK(DeleteObject(cacheBlack));
    BITMAPINFO query{};
    query.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    query.bmiHeader.biHeight = -64;
    query.bmiHeader.biBitCount = 16;
    CHECK(GetDIBits(dc,bitmap,0,1,nullptr,&query,DIB_RGB_COLORS) != 0);
    CHECK(query.bmiHeader.biBitCount == 16 && query.bmiHeader.biHeight == -64 && query.bmiHeader.biSizeImage == 128*64*2);
    std::vector<unsigned char> bounded(128*64*2+2,0x5a);
    CHECK(GetDIBits(dc,bitmap,0,64,bounded.data()+1,&query,DIB_RGB_COLORS) == 64);
    CHECK(bounded.front() == 0x5a && bounded.back() == 0x5a);
    DIBSECTION section{};
    CHECK(GetObjectA(bitmap,sizeof(section),&section) == sizeof(section));
    CHECK(section.dsBm.bmWidth == 128 && section.dsBm.bmHeight == 64 && section.dsBm.bmBitsPixel == 32 && section.dsBm.bmBits);

    RECT full{0,0,128,64};
    HBRUSH black = CreateSolidBrush(RGB(0,0,0));
    CHECK(FillRect(dc,&full,black));
    HRGN clip = CreateRectRgn(5,5,12,18);
    CHECK(SelectClipRgn(dc,clip) == 2);
    CHECK(DeleteObject(clip)); // The DC holds a copy of a clipping region.
    HRGN copy = CreateRectRgn(0,0,1,1);
    CHECK(GetClipRgn(dc,copy) == 1);
    RECT bounds{};
    CHECK(GetRgnBox(copy,&bounds) == 2 && bounds.left == 5 && bounds.bottom == 18);
    CHECK(DeleteObject(copy));
    CHECK(ExtTextOutW(dc,0,0,0,nullptr,L"WWW",3,nullptr));
    const auto clipped = Pixels(dc,bitmap,128,64);
    CHECK(Ink(clipped));
    for (int y = 0; y < 64; ++y) for (int x = 0; x < 128; ++x)
        if (x < 5 || x >= 12 || y < 5 || y >= 18)
            CHECK(clipped[4*(y*128+x)] == 0 && clipped[4*(y*128+x)+1] == 0 && clipped[4*(y*128+x)+2] == 0);
    CHECK(SelectClipRgn(dc,nullptr) == 2);
    CHECK(FillRect(dc,&full,black));
    SetBkColor(dc,RGB(255,0,0));
    RECT red{0,0,2,2};
    CHECK(ExtTextOutW(dc,0,0,ETO_OPAQUE,&red,nullptr,0,nullptr));
    auto color = Pixels(dc,bitmap,128,64);
    CHECK(color[0] == 0 && color[1] == 0 && color[2] == 255 && color[3] == 0);
    CHECK(StretchBlt(dc,4,0,4,4,dc,0,0,2,2,SRCCOPY));
    color = Pixels(dc,bitmap,128,64);
    CHECK(color[4*4+2] == 255 && color[4*(3*128+7)+2] == 255);
    CHECK(!StretchBlt(dc,0,0,1,1,dc,0,0,1,1,0));
    CHECK(!ExtTextOutW(dc,0,0,0x10,nullptr,L"A",1,nullptr));
    CHECK(!GetTextExtentPoint32W(nullptr,L"A",1,&total));
    CHECK(!GetTextExtentPoint32W(dc,L"A",-1,&total));
    CHECK(!CreateCompatibleBitmap(dc,-1,1));
    CHECK(!CreateCompatibleBitmap(dc,std::numeric_limits<int>::max()/4,4));
    RECT overflow{std::numeric_limits<LONG>::max(),0,std::numeric_limits<LONG>::max(),1};
    CHECK(!OffsetRect(&overflow,1,0) && overflow.left == std::numeric_limits<LONG>::max());

    char temporary[] = "/tmp/fl-gdi-bmp-XXXXXX";
    CHECK(mkdtemp(temporary));
    const std::filesystem::path directory(temporary);
    const auto imagePath = directory / "MixedCase.BMP";
    const unsigned char bmp[] = {
        'B','M',70,0,0,0,0,0,0,0,54,0,0,0,
        40,0,0,0,2,0,0,0,2,0,0,0,1,0,24,0,0,0,0,0,
        16,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
        255,0,0,255,255,255,0,0, 0,0,255,0,255,0,0,0
    };
    { std::ofstream file(imagePath,std::ios::binary); file.write(reinterpret_cast<const char*>(bmp),sizeof(bmp)); }
    std::string requested = (directory / "mixedcase.bmp").string();
    std::replace(requested.begin(),requested.end(),'/','\\');
    const auto image = LoadImageA(nullptr,requested.c_str(),IMAGE_BITMAP,0,0,LR_LOADFROMFILE | LR_CREATEDIBSECTION);
    CHECK(image);
    const auto imagePixels = Pixels(dc,image,2,2);
    const std::vector<unsigned char> expected = {0,0,255,0,0,255,0,0,255,0,0,0,255,255,255,0};
    CHECK(imagePixels == expected);
    CHECK(DeleteObject(image));
    { std::ofstream file(imagePath,std::ios::binary | std::ios::trunc); file.write(reinterpret_cast<const char*>(bmp),sizeof(bmp)-1); }
    CHECK(!LoadImageA(nullptr,requested.c_str(),IMAGE_BITMAP,0,0,LR_LOADFROMFILE));
    std::filesystem::remove_all(directory);

    // Actual Common DeviceTRC and RDL node execution over the new raster target.
    CHECK(FillRect(dc,&full,black));
    CHECK(InitializeRichText(768));
    TextRenderContext::FontDesc desc{};
    desc.Name = "DejaVu Sans"; desc.Size = 24;
    DeviceTRC::static_set_font(0,desc,1.0f);
    {
        DeviceTRC context(dc);
        context.CurrentAttrs.Packed = 0xffffff00;
        VisualSize size{};
        context.get_text_visual_size(L"Freelancer",size,-1);
        CHECK(size.Width > 0 && size.Height > 0);
        CHECK(context.get_cell_width() > 0 && context.get_cell_height() > 0);
        RenderDisplayList list;
        XMLReader reader;
        const std::string xml = "<RDL><TEXT>Freelancer</TEXT></RDL>";
        CHECK(reader.read_buffer(list,xml.data(),xml.size()));
        list.execute(context,true);
        CHECK(context.PosH > 0 && Ink(Pixels(dc,bitmap,128,64)));
        RECT clipRect{2,3,40,30}, returned{};
        context.set_clip_rect(clipRect);
        context.get_clip_rect(returned);
        CHECK(returned.left == 2 && returned.top == 3 && returned.right == 40 && returned.bottom == 30);
    }
    ShutdownRichText();
    SelectClipRgn(dc,nullptr);
    CHECK(DeleteObject(black));
    CHECK(SelectObject(dc,oldFont) == font);
    CHECK(DeleteObject(font));
    CHECK(SelectObject(dc,oldBitmap) == bitmap);
    CHECK(DeleteObject(bitmap));
    CHECK(DeleteDC(dc));
    CHECK(!DeleteDC(dc));
    std::printf("checks=%d failures=%d\n",Checks,Failures);
    return Failures ? 1 : 0;
}
