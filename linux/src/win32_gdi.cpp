#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_TRUETYPE_TABLES_H
#include <fontconfig/fontconfig.h>
#include "linux_port/win32_gdi.h"
#include "linux_port/path_util.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <cstdlib>
#include <fstream>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace {
enum class Kind { Font, Bitmap, Brush, Region, DC };
struct Object {
    explicit Object(Kind value) : kind(value) {}
    virtual ~Object() = default;
    Kind kind;
    bool stock = false;
};
struct Font final : Object {
    Font() : Object(Kind::Font) {}
    ~Font() override {
        if (face) FT_Done_Face(face);
        if (library) FT_Done_FreeType(library);
    }
    FT_Library library = nullptr;
    FT_Face face = nullptr;
    int ascent = 0;
    int descent = 0;
    LOGFONTA description{};
    // Rendered-glyph memo for ExtTextOutW. FT_LOAD_RENDER output depends only
    // on (face, glyph index) and the face's fixed hinting/subpixel settings;
    // those are established once in MakeFont (FT_Set_Pixel_Sizes/
    // FT_Select_Charmap) and never mutated, and each Font owns exactly one
    // FT_Face for its lifetime, so a cached raster replays bit-identical
    // blits. Without this, scrolling text (e.g. the Credits page, 20 full
    // document re-rasters per second) re-runs the FreeType rasterizer on
    // every glyph of every run each rebuild -- measured 39 ms of the 82 ms
    // per-rebuild replay cost on i686, which starves the once-per-frame
    // message pump (pointer stutter).
    struct RenderedGlyph {
        unsigned width = 0, rows = 0;
        int pitch = 0, left = 0, top = 0;
        FT_Fixed advance_x = 0;
        int pixel_mode = 0;
        std::vector<unsigned char> buffer;
    };
    std::unordered_map<FT_UInt, RenderedGlyph> rendered;
    // Keep the cache bounded by the face's glyph set rather than by arbitrary
    // UI strings (chat and save names are not a finite corpus).
    std::unordered_map<FT_UInt, FT_Fixed> advances;
};
struct Bitmap final : Object {
    Bitmap(int w, int h) : Object(Kind::Bitmap), width(w), height(h), pixels(std::size_t(w)*h) {}
    int width, height;
    std::vector<std::uint32_t> pixels; // top-down BGRX
};
struct Brush final : Object {
    explicit Brush(COLORREF value) : Object(Kind::Brush), color(value) {}
    COLORREF color;
};
struct Region final : Object {
    explicit Region(RECT value) : Object(Kind::Region), rect(value) {}
    RECT rect;
};
struct DC final : Object {
    DC() : Object(Kind::DC) {}
    std::shared_ptr<Font> font;
    std::shared_ptr<Bitmap> bitmap;
    std::shared_ptr<Brush> brush;
    std::optional<RECT> clip;
    COLORREF foreground = RGB(0,0,0), background = RGB(255,255,255);
    UINT align = 0;
    int backgroundMode = OPAQUE;
};
struct State {
    ~State() { objects.clear(); stockFont.reset(); stockBitmap.reset(); stockBrush.reset(); if (config) FcConfigDestroy(config); }
    std::recursive_mutex mutex;
    std::unordered_map<void*, std::shared_ptr<Object>> objects;
    std::shared_ptr<Font> stockFont;
    std::shared_ptr<Bitmap> stockBitmap;
    std::shared_ptr<Brush> stockBrush;
    FcConfig* config = nullptr;
} state;

BOOL Fail(DWORD error = 87) { SetLastError(error); return FALSE; }
template<class T> T* Get(void* handle, Kind kind) {
    auto it = state.objects.find(handle);
    if (it == state.objects.end() || it->second->kind != kind) { SetLastError(6); return nullptr; }
    return static_cast<T*>(it->second.get());
}
template<class T> void* Register(const std::shared_ptr<T>& value) {
    state.objects.emplace(value.get(), value);
    return value.get();
}
std::shared_ptr<Font> MakeFont(const LOGFONTA& desc) {
    if (desc.lfEscapement || desc.lfOrientation || desc.lfWidth) { Fail(50); return {}; }
    if (!state.config) {
        state.config = FcInitLoadConfigAndFonts();
        if (state.config) {
            // The original installer supplied the game's fonts separately.
            // Load copies placed alongside DATA/FONTS for this process only.
            const char* data = std::getenv("FREELANCER_DATA");
            if (data && *data) {
                const auto dir = fl_port::resolve_path_case_insensitive(data, "FONTS");
                if (dir) FcConfigAppFontAddDir(state.config,
                    reinterpret_cast<const FcChar8*>(dir->c_str()));
            }
        }
    }
    if (!state.config) { Fail(8); return {}; }
    using Pattern = std::unique_ptr<FcPattern, decltype(&FcPatternDestroy)>;
    Pattern pattern(FcPatternCreate(), FcPatternDestroy);
    if (!pattern) { Fail(8); return {}; }
    const std::string family(desc.lfFaceName, strnlen(desc.lfFaceName, sizeof(desc.lfFaceName)));
    if (!FcPatternAddString(pattern.get(), FC_FAMILY, reinterpret_cast<const FcChar8*>(family.empty() ? "sans-serif" : family.c_str())) ||
        !FcPatternAddInteger(pattern.get(), FC_WEIGHT, desc.lfWeight >= 600 ? FC_WEIGHT_BOLD : FC_WEIGHT_REGULAR) ||
        !FcPatternAddInteger(pattern.get(), FC_SLANT, desc.lfItalic ? FC_SLANT_ITALIC : FC_SLANT_ROMAN)) { Fail(8); return {}; }
    if (!FcConfigSubstitute(state.config, pattern.get(), FcMatchPattern)) { Fail(8); return {}; }
    FcDefaultSubstitute(pattern.get());
    FcResult result;
    Pattern match(FcFontMatch(state.config, pattern.get(), &result), FcPatternDestroy);
    FcChar8* file = nullptr;
    int index = 0;
    if (!match || FcPatternGetString(match.get(), FC_FILE, 0, &file) != FcResultMatch) { Fail(2); return {}; }
    FcPatternGetInteger(match.get(), FC_INDEX, 0, &index);
    auto font = std::make_shared<Font>();
    if (FT_Init_FreeType(&font->library) ||
        FT_New_Face(font->library, reinterpret_cast<const char*>(file), index, &font->face)) { Fail(13); return {}; }
    std::int64_t height = desc.lfHeight;
    if (height < 0) height = -height;
    if (!height) height = 16;
    const auto* os2 = static_cast<const TT_OS2*>(FT_Get_Sfnt_Table(font->face, ft_sfnt_os2));
    const bool hasWindowsMetrics = os2 && os2->version != 0xffff && os2->usWinAscent != 0;
    const int designHeight = hasWindowsMetrics ? os2->usWinAscent + os2->usWinDescent
                                               : font->face->ascender - font->face->descender;
    if (desc.lfHeight > 0 && designHeight > 0 && font->face->units_per_EM) {
        // Positive LOGFONT heights specify the GDI cell, including internal leading.
        const auto scaledHeight = height * font->face->units_per_EM;
        height = std::max<std::int64_t>(1, (scaledHeight + designHeight / 2) / designHeight);
    }
    if (height > 65535 || FT_Set_Pixel_Sizes(font->face, 0, static_cast<FT_UInt>(height)) ||
        FT_Select_Charmap(font->face, FT_ENCODING_UNICODE)) { Fail(87); return {}; }

    const auto& size = font->face->size->metrics;
    if (hasWindowsMetrics) {
        // Use the same cell metrics for measurement and glyph baseline placement.
        font->ascent = int((FT_MulFix(os2->usWinAscent, size.y_scale) + 32) / 64);
        font->descent = int((FT_MulFix(os2->usWinDescent, size.y_scale) + 32) / 64);
    } else {
        font->ascent = int((size.ascender + 63) / 64);
        font->descent = int((size.ascender - size.descender + 63) / 64) - font->ascent;
    }
    font->description = desc;
    return font;
}
std::uint32_t Pixel(COLORREF color) {
    return ((color & 255) << 16) | (color & 0xff00) | ((color >> 16) & 255);
}
RECT Bounds(const DC& dc, const RECT* extra = nullptr) {
    RECT bounds{0,0,dc.bitmap->width,dc.bitmap->height};
    auto intersect = [&](const RECT& clip) {
        bounds.left = std::max(bounds.left, clip.left); bounds.top = std::max(bounds.top, clip.top);
        bounds.right = std::min(bounds.right, clip.right); bounds.bottom = std::min(bounds.bottom, clip.bottom);
    };
    if (dc.clip) intersect(*dc.clip);
    if (extra) intersect(*extra);
    return bounds;
}
void Fill(DC& dc, const RECT& rect, COLORREF color, const RECT* extra = nullptr) {
    RECT bounds = Bounds(dc, extra);
    bounds.left = std::max(bounds.left, rect.left); bounds.top = std::max(bounds.top, rect.top);
    bounds.right = std::min(bounds.right, rect.right); bounds.bottom = std::min(bounds.bottom, rect.bottom);
    for (int y = bounds.top; y < bounds.bottom; ++y)
        for (int x = bounds.left; x < bounds.right; ++x)
            dc.bitmap->pixels[std::size_t(y)*dc.bitmap->width+x] = Pixel(color);
}
void Blend(DC& dc, const RECT& clip, std::int64_t x, std::int64_t y, unsigned alpha) {
    if (x < clip.left || x >= clip.right || y < clip.top || y >= clip.bottom) return;
    auto& pixel = dc.bitmap->pixels[std::size_t(y)*dc.bitmap->width+std::size_t(x)];
    const auto color = Pixel(dc.foreground);
    std::uint32_t blended = 0;
    for (unsigned shift : {0u,8u,16u}) {
        const unsigned value = (((color >> shift) & 255)*alpha + ((pixel >> shift) & 255)*(255-alpha) + 127)/255;
        blended |= value << shift;
    }
    pixel = blended;
}
int Height(const Font& font) { return font.ascent + font.descent; }
int Ascent(const Font& font) { return font.ascent; }
bool Measure(Font& font, const wchar_t* text, int count, int maxWidth, int* fit, int* cumulative, SIZE& size) {
    if (count < 0 || (!text && count)) { Fail(); return false; }
    std::int64_t pen = 0;
    FT_UInt previous = 0;
    int fitted = 0;
    bool overflow = false;
    for (int i = 0; i < count; ++i) {
        const FT_UInt glyph = FT_Get_Char_Index(font.face, static_cast<FT_ULong>(text[i]));
        FT_Vector kern{};
        if (previous && glyph && FT_HAS_KERNING(font.face)) FT_Get_Kerning(font.face, previous, glyph, FT_KERNING_DEFAULT, &kern);
        auto advance = font.advances.find(glyph);
        if (advance == font.advances.end()) {
            if (FT_Load_Glyph(font.face, glyph, FT_LOAD_DEFAULT)) { Fail(13); return false; }
            advance = font.advances.emplace(glyph, font.face->glyph->advance.x).first;
        }
        pen += kern.x / 64 + advance->second / 64;
        if (pen < 0 || pen > std::numeric_limits<LONG>::max()) { Fail(534); return false; }
        if (!overflow && pen <= maxWidth) ++fitted; else overflow = true;
        if (cumulative) cumulative[i] = int(pen);
        previous = glyph;
    }
    size.cx = LONG(pen);
    size.cy = Height(font);
    if (fit) *fit = fitted;
    return true;
}
std::shared_ptr<Bitmap> MakeBitmap(int width, int height) {
    if (width <= 0 || height <= 0 || width > std::numeric_limits<int>::max()/4) {
        Fail();
        return {};
    }
    const auto pixels = std::uint64_t(width) * height;
    // GetDIBits reports the byte size through BITMAPINFOHEADER::biSizeImage.
    if (pixels > std::numeric_limits<DWORD>::max() / sizeof(std::uint32_t) ||
        pixels > std::vector<std::uint32_t>().max_size()) {
        Fail();
        return {};
    }
    return std::make_shared<Bitmap>(width,height);
}
} // namespace

extern "C" {
HFONT WINAPI CreateFontIndirectA(const void* value) {
    std::lock_guard<std::recursive_mutex> lock(state.mutex);
    if (!value) { Fail(); return nullptr; }
    try { auto font = MakeFont(*static_cast<const LOGFONTA*>(value)); return font ? static_cast<HFONT>(Register(font)) : nullptr; }
    catch (const std::bad_alloc&) { Fail(8); return nullptr; }
}
HDC WINAPI CreateCompatibleDC(HDC input) {
    std::lock_guard<std::recursive_mutex> lock(state.mutex);
    if (input && !Get<DC>(input,Kind::DC)) return nullptr;
    try {
        if (!state.stockFont) {
            LOGFONTA desc{}; desc.lfHeight = -16;
            auto font = MakeFont(desc);
            if (!font) return nullptr;
            font->stock = true; Register(font); state.stockFont = font;
        }
        if (!state.stockBitmap) { auto bitmap = MakeBitmap(1,1); bitmap->stock = true; Register(bitmap); state.stockBitmap = bitmap; }
        if (!state.stockBrush) { auto brush = std::make_shared<Brush>(RGB(255,255,255)); brush->stock = true; Register(brush); state.stockBrush = brush; }
        auto dc = std::make_shared<DC>(); dc->font = state.stockFont; dc->bitmap = state.stockBitmap; dc->brush = state.stockBrush;
        return Register(dc);
    } catch (const std::bad_alloc&) { Fail(8); return nullptr; }
}
HDC WINAPI GetDC(HWND window) {
    if (window) { Fail(50); return nullptr; } // Window surfaces belong to the SDL backend.
    return CreateCompatibleDC(nullptr);
}
BOOL WINAPI DeleteDC(HDC handle) {
    std::lock_guard<std::recursive_mutex> lock(state.mutex);
    if (!Get<DC>(handle,Kind::DC)) return FALSE;
    state.objects.erase(handle); return TRUE;
}
int WINAPI ReleaseDC(HWND window, HDC handle) {
    if (window || !DeleteDC(handle)) return 0;
    return 1;
}
HBITMAP WINAPI CreateCompatibleBitmap(HDC handle, int width, int height) {
    std::lock_guard<std::recursive_mutex> lock(state.mutex);
    if (!Get<DC>(handle,Kind::DC)) return nullptr;
    try { auto bitmap = MakeBitmap(width,height); return bitmap ? Register(bitmap) : nullptr; }
    catch (const std::bad_alloc&) { Fail(8); return nullptr; }
}
HGDIOBJ WINAPI SelectObject(HDC handle, HGDIOBJ selected) {
    std::lock_guard<std::recursive_mutex> lock(state.mutex);
    auto* dc = Get<DC>(handle,Kind::DC);
    auto it = state.objects.find(selected);
    if (!dc || it == state.objects.end()) { Fail(6); return nullptr; }
    const auto& object = it->second;
    void* old = nullptr;
    if (object->kind == Kind::Font) { old = dc->font.get(); dc->font = std::static_pointer_cast<Font>(object); }
    else if (object->kind == Kind::Bitmap) {
        old = dc->bitmap.get();
        if (old != selected && !object->stock && object.use_count() > 1) { Fail(170); return nullptr; }
        dc->bitmap = std::static_pointer_cast<Bitmap>(object);
    } else if (object->kind == Kind::Brush) { old = dc->brush.get(); dc->brush = std::static_pointer_cast<Brush>(object); }
    else { Fail(); return nullptr; }
    return old;
}
BOOL WINAPI DeleteObject(HGDIOBJ handle) {
    std::lock_guard<std::recursive_mutex> lock(state.mutex);
    auto it = state.objects.find(handle);
    if (it == state.objects.end()) return Fail(6);
    if (it->second->stock || it->second->kind == Kind::DC || it->second.use_count() != 1) return Fail(170);
    state.objects.erase(it); return TRUE;
}
UINT WINAPI SetTextAlign(HDC handle, UINT align) {
    std::lock_guard<std::recursive_mutex> lock(state.mutex); auto* dc = Get<DC>(handle,Kind::DC);
    if (!dc) return UINT(-1);
    if ((align & ~30u) || (align & 6u) == 4 || (align & 24u) == 16) { Fail(50); return UINT(-1); }
    const auto old = dc->align; dc->align = align; return old;
}
COLORREF WINAPI SetBkColor(HDC handle, COLORREF color) {
    std::lock_guard<std::recursive_mutex> lock(state.mutex); auto* dc = Get<DC>(handle,Kind::DC);
    if (!dc) return COLORREF(-1); const auto old = dc->background; dc->background = color; return old;
}
COLORREF WINAPI SetTextColor(HDC handle, COLORREF color) {
    std::lock_guard<std::recursive_mutex> lock(state.mutex); auto* dc = Get<DC>(handle,Kind::DC);
    if (!dc) return COLORREF(-1); const auto old = dc->foreground; dc->foreground = color; return old;
}
int WINAPI SetBkMode(HDC handle, int mode) {
    std::lock_guard<std::recursive_mutex> lock(state.mutex); auto* dc = Get<DC>(handle,Kind::DC);
    if (!dc) return 0; if (mode != OPAQUE && mode != TRANSPARENT) { Fail(); return 0; }
    const auto old = dc->backgroundMode; dc->backgroundMode = mode; return old;
}
BOOL WINAPI GetTextMetricsA(HDC handle, LPTEXTMETRIC metrics) {
    std::lock_guard<std::recursive_mutex> lock(state.mutex); auto* dc = Get<DC>(handle,Kind::DC);
    if (!dc || !metrics) return Fail();
    const auto& font = *dc->font; const auto& m = font.face->size->metrics;
    *metrics = {}; metrics->tmHeight = Height(font); metrics->tmAscent = Ascent(font);
    metrics->tmDescent = metrics->tmHeight - metrics->tmAscent;
    metrics->tmInternalLeading = std::max<LONG>(0,metrics->tmHeight-font.face->size->metrics.y_ppem);
    metrics->tmPitchAndFamily = (FT_IS_FIXED_WIDTH(font.face) ? 0 : 1) | (FT_IS_SFNT(font.face) ? 4 : 2);
    metrics->tmExternalLeading = std::max<LONG>(0, LONG((m.height+63)/64)-metrics->tmHeight);
    metrics->tmMaxCharWidth = LONG((m.max_advance+63)/64);
    if (FT_Load_Char(font.face,'x',FT_LOAD_DEFAULT)) return Fail(13);
    metrics->tmAveCharWidth = LONG(font.face->glyph->advance.x/64);
    metrics->tmWeight = font.description.lfWeight ? font.description.lfWeight : 400; metrics->tmItalic = font.description.lfItalic;
    metrics->tmUnderlined = font.description.lfUnderline; metrics->tmStruckOut = font.description.lfStrikeOut;
    metrics->tmDigitizedAspectX = metrics->tmDigitizedAspectY = 96;
    metrics->tmFirstChar = 32; metrics->tmLastChar = 255; metrics->tmDefaultChar = '?'; metrics->tmBreakChar = ' ';
    metrics->tmCharSet = font.description.lfCharSet;
    return TRUE;
}
BOOL WINAPI GetTextExtentExPointW(HDC handle, LPCWSTR text, int count, int maxWidth, LPINT fit, LPINT widths, LPSIZE size) {
    std::lock_guard<std::recursive_mutex> lock(state.mutex); auto* dc = Get<DC>(handle,Kind::DC);
    if (!dc || !size || maxWidth < 0) return Fail();
    try { return Measure(*dc->font,text,count,maxWidth,fit,widths,*size) ? TRUE : FALSE; }
    catch (const std::bad_alloc&) { return Fail(8); }
}
BOOL WINAPI GetTextExtentPoint32W(HDC handle, LPCWSTR text, int count, LPSIZE size) {
    return GetTextExtentExPointW(handle,text,count,std::numeric_limits<int>::max(),nullptr,nullptr,size);
}
BOOL WINAPI GetTextExtentPointW(HDC handle, LPCWSTR text, int count, LPSIZE size) { return GetTextExtentPoint32W(handle,text,count,size); }
BOOL WINAPI GetCharWidthW(HDC handle, UINT first, UINT last, LPINT widths) {
    std::lock_guard<std::recursive_mutex> lock(state.mutex); auto* dc = Get<DC>(handle,Kind::DC);
    if (!dc || !widths || first > last || last > 0x10ffff) return Fail();
    for (unsigned code = first; code <= last; ++code) {
        if (FT_Load_Char(dc->font->face,code,FT_LOAD_DEFAULT)) return Fail(13);
        widths[code-first] = int(dc->font->face->glyph->advance.x/64);
    }
    return TRUE;
}
BOOL WINAPI ExtTextOutW(HDC handle, int x, int y, UINT options, const RECT* rect, LPCWSTR text, UINT count, const int* advances) {
    std::lock_guard<std::recursive_mutex> lock(state.mutex); auto* dc = Get<DC>(handle,Kind::DC);
    if (!dc || count > unsigned(std::numeric_limits<int>::max()) || (!text && count)) return Fail();
    if (options & ~(ETO_CLIPPED | ETO_OPAQUE)) return Fail(50);
    SIZE size{};
    try {
        if (!Measure(*dc->font,text,int(count),std::numeric_limits<int>::max(),nullptr,nullptr,size)) return FALSE;
    } catch (const std::bad_alloc&) { return Fail(8); }
    std::int64_t start = x;
    if ((dc->align & 6) == 2) start -= size.cx;
    if ((dc->align & 6) == 6) start -= size.cx/2;
    std::int64_t baseline = y;
    if ((dc->align & 24) == 0) baseline += Ascent(*dc->font);
    if ((dc->align & 24) == 8) baseline -= Height(*dc->font)-Ascent(*dc->font);
    const RECT* extra = options & ETO_CLIPPED ? rect : nullptr;
    const RECT clip = Bounds(*dc,extra);
    if ((options & ETO_OPAQUE) && rect) Fill(*dc,*rect,dc->background);
    if (dc->backgroundMode == OPAQUE && count) {
        // Clip the wide intermediate coordinates before narrowing to Win32 LONG.
        auto narrow = [](std::int64_t value) { return LONG(std::clamp<std::int64_t>(value, std::numeric_limits<LONG>::min(),std::numeric_limits<LONG>::max())); };
        RECT background{narrow(start),narrow(baseline-Ascent(*dc->font)),narrow(start+size.cx),narrow(baseline-Ascent(*dc->font)+size.cy)};
        Fill(*dc,background,dc->background,extra);
    }
    std::int64_t pen = start;
    FT_UInt previous = 0;
    auto face = dc->font->face;
    for (unsigned i = 0; i < count; ++i) {
        const FT_UInt glyph = FT_Get_Char_Index(face,static_cast<FT_ULong>(text[i]));
        if (!advances && previous && glyph && FT_HAS_KERNING(face)) { FT_Vector kern{}; FT_Get_Kerning(face,previous,glyph,FT_KERNING_DEFAULT,&kern); pen += kern.x/64; }
        auto Rendered = dc->font->rendered.find(glyph);
        if (Rendered == dc->font->rendered.end()) {
            if (FT_Load_Glyph(face,glyph,FT_LOAD_RENDER)) return Fail(13);
            const auto& Fresh = face->glyph->bitmap;
            if (Fresh.pixel_mode != FT_PIXEL_MODE_GRAY && Fresh.pixel_mode != FT_PIXEL_MODE_MONO && Fresh.rows) return Fail(50);
            Font::RenderedGlyph Entry;
            Entry.width = Fresh.width; Entry.rows = Fresh.rows;
            Entry.pitch = Fresh.pitch >= 0 ? Fresh.pitch : -Fresh.pitch;
            Entry.left = face->glyph->bitmap_left; Entry.top = face->glyph->bitmap_top;
            Entry.pixel_mode = Fresh.pixel_mode;
            Entry.advance_x = face->glyph->advance.x;
            const std::ptrdiff_t Stride = Entry.pitch;
            try {
                if (Fresh.buffer && Fresh.rows && Stride) {
                    Entry.buffer.resize(std::size_t(Fresh.rows) * std::size_t(Stride));
                    for (unsigned row = 0; row < Fresh.rows; ++row) {
                        const unsigned char* source = Fresh.buffer + (Fresh.pitch >= 0
                            ? std::ptrdiff_t(row) * Fresh.pitch
                            : std::ptrdiff_t(Fresh.rows - 1 - row) * -Fresh.pitch);
                        std::memcpy(Entry.buffer.data() + std::size_t(row) * std::size_t(Stride),
                                    source, std::size_t(Stride));
                    }
                }
                dc->font->advances.emplace(glyph, Entry.advance_x);
                Rendered = dc->font->rendered.emplace(glyph, std::move(Entry)).first;
            } catch (const std::bad_alloc&) { return Fail(8); }
        }
        const Font::RenderedGlyph& Bitmap = Rendered->second;
        // Clip the blit rectangle up front: rows/columns fully outside the
        // DC clip (the common case for scrolled-out text) never enter the
        // per-pixel loop.  clip is inside the bitmap extent (Bounds()), so
        // the direct accesses below are in range.
        const std::int64_t GlyphX = pen + Bitmap.left;
        const std::int64_t GlyphY = baseline - Bitmap.top;
        std::int64_t Col0 = 0;
        std::int64_t Col1 = Bitmap.width;
        if (GlyphX < clip.left) Col0 = clip.left - GlyphX;
        if (GlyphX + std::int64_t(Bitmap.width) > clip.right) Col1 = clip.right - GlyphX;
        if (Col1 < Col0) Col1 = Col0;
        for (unsigned row = 0; row < Bitmap.rows; ++row) {
            const std::int64_t y = GlyphY + std::int64_t(row);
            if (y < clip.top || y >= clip.bottom) continue;
            const auto pitch = std::ptrdiff_t(Bitmap.pitch);
            const unsigned char* data = Bitmap.buffer.data() + std::ptrdiff_t(row) * pitch;
            std::uint32_t* const DestRow = &dc->bitmap->pixels[std::size_t(y)*dc->bitmap->width];
            for (std::int64_t column = Col0; column < Col1; ++column) {
                const unsigned alpha = Bitmap.pixel_mode == FT_PIXEL_MODE_MONO ? (data[column/8] & (0x80 >> (column%8)) ? 255 : 0) : data[column];
                // Exact identities of Blend()'s rounding:
                //   alpha 0   -> (0 + p*255 + 127)/255 == p        (no write)
                //   alpha 255 -> (c*255 + 0 + 127)/255 == c        (store)
                if (alpha == 0) continue;
                if (alpha == 255) { DestRow[std::size_t(GlyphX + column)] = Pixel(dc->foreground); continue; }
                Blend(*dc,clip,GlyphX+column,y,alpha);
            }
        }
        pen += advances ? advances[i] : Bitmap.advance_x/64;
        previous = glyph;
    }
    if (dc->font->description.lfUnderline || dc->font->description.lfStrikeOut) {
        const std::int64_t line = dc->font->description.lfStrikeOut ? baseline-Ascent(*dc->font)/3 : baseline+1;
        for (std::int64_t px = std::max<std::int64_t>(start,clip.left); px < std::min<std::int64_t>(pen,clip.right); ++px)
            Blend(*dc,clip,px,line,255);
    }
    return TRUE;
}
int WINAPI GetDIBits(HDC handle, HBITMAP value, UINT start, UINT lines, LPVOID output, LPBITMAPINFO info, UINT usage) {
    std::lock_guard<std::recursive_mutex> lock(state.mutex);
    if (!Get<DC>(handle,Kind::DC)) return 0;
    auto* bitmap = Get<Bitmap>(value,Kind::Bitmap);
    if (!bitmap || !info || usage != DIB_RGB_COLORS || info->bmiHeader.biSize < sizeof(BITMAPINFOHEADER)) { Fail(); return 0; }
    auto& header = info->bmiHeader;
    const unsigned bits = header.biBitCount ? header.biBitCount : 32;
    if (output && ((header.biWidth && header.biWidth != bitmap->width) ||
        (header.biHeight && std::int64_t(header.biHeight) != bitmap->height && std::int64_t(header.biHeight) != -bitmap->height))) { Fail(); return 0; }
    if ((bits != 16 && bits != 24 && bits != 32) || header.biCompression != BI_RGB) { Fail(50); return 0; }
    const std::uint64_t stride = ((std::uint64_t(bitmap->width)*bits + 31)/32)*4;
    if (stride*bitmap->height > std::numeric_limits<DWORD>::max()) { Fail(534); return 0; }
    const bool topDown = header.biHeight < 0;
    header.biWidth = bitmap->width; header.biHeight = topDown ? -bitmap->height : bitmap->height;
    header.biPlanes = 1; header.biBitCount = bits; header.biSizeImage = DWORD(stride*bitmap->height);
    header.biClrUsed = header.biClrImportant = 0;
    if (!output) return bitmap->height;
    if (start > unsigned(bitmap->height) || lines > unsigned(bitmap->height)-start) { Fail(); return 0; }
    for (unsigned row = 0; row < lines; ++row) {
        const unsigned y = topDown ? start+row : unsigned(bitmap->height)-1-start-row;
        auto* dest = static_cast<unsigned char*>(output)+std::size_t(row)*std::size_t(stride);
        std::memset(dest,0,std::size_t(stride));
        for (int x = 0; x < bitmap->width; ++x) {
            const auto pixel = bitmap->pixels[std::size_t(y)*bitmap->width+x];
            if (bits == 16) {
                const unsigned rgb555 = ((pixel >> 9) & 0x7c00) | ((pixel >> 6) & 0x3e0) | ((pixel >> 3) & 31);
                dest[2*x] = static_cast<unsigned char>(rgb555); dest[2*x+1] = static_cast<unsigned char>(rgb555 >> 8);
            } else {
                dest[(bits/8)*x] = pixel & 255; dest[(bits/8)*x+1] = (pixel >> 8) & 255;
                dest[(bits/8)*x+2] = (pixel >> 16) & 255;
            }
        }
    }
    return int(lines);
}
int WINAPI GetObjectA(HANDLE handle, int capacity, LPVOID output) {
    std::lock_guard<std::recursive_mutex> lock(state.mutex);
    auto* bitmap = Get<Bitmap>(handle,Kind::Bitmap);
    if (!bitmap || !output || capacity < int(sizeof(BITMAP))) { Fail(); return 0; }
    DIBSECTION section{};
    section.dsBm.bmWidth = bitmap->width; section.dsBm.bmHeight = bitmap->height;
    section.dsBm.bmWidthBytes = bitmap->width*4; section.dsBm.bmPlanes = 1; section.dsBm.bmBitsPixel = 32;
    section.dsBm.bmBits = bitmap->pixels.data();
    section.dsBmih.biSize = sizeof(BITMAPINFOHEADER); section.dsBmih.biWidth = bitmap->width;
    section.dsBmih.biHeight = -bitmap->height; section.dsBmih.biPlanes = 1; section.dsBmih.biBitCount = 32;
    const int size = capacity >= int(sizeof(DIBSECTION)) ? sizeof(DIBSECTION) : sizeof(BITMAP);
    std::memcpy(output,&section,size); return size;
}
HBRUSH WINAPI CreateSolidBrush(COLORREF color) {
    std::lock_guard<std::recursive_mutex> lock(state.mutex);
    try { return Register(std::make_shared<Brush>(color)); }
    catch (const std::bad_alloc&) { Fail(8); return nullptr; }
}
int WINAPI FillRect(HDC handle, const RECT* rect, HBRUSH handleBrush) {
    std::lock_guard<std::recursive_mutex> lock(state.mutex); auto* dc = Get<DC>(handle,Kind::DC);
    auto* brush = Get<Brush>(handleBrush,Kind::Brush);
    if (!dc || !brush || !rect) { Fail(); return 0; }
    Fill(*dc,*rect,brush->color); return 1;
}
BOOL WINAPI OffsetRect(LPRECT rect, int x, int y) {
    if (!rect) return Fail();
    const std::int64_t l = std::int64_t(rect->left)+x, r = std::int64_t(rect->right)+x;
    const std::int64_t t = std::int64_t(rect->top)+y, b = std::int64_t(rect->bottom)+y;
    for (auto v : {l,r,t,b}) if (v < std::numeric_limits<LONG>::min() || v > std::numeric_limits<LONG>::max()) return Fail(534);
    *rect = {LONG(l),LONG(t),LONG(r),LONG(b)}; return TRUE;
}
HRGN WINAPI CreateRectRgn(int left, int top, int right, int bottom) {
    std::lock_guard<std::recursive_mutex> lock(state.mutex);
    RECT rect{left,top,right,bottom};
    if (right <= left || bottom <= top) rect = {};
    try { return Register(std::make_shared<Region>(rect)); }
    catch (const std::bad_alloc&) { Fail(8); return nullptr; }
}
HRGN WINAPI CreateRectRgnIndirect(const RECT* rect) {
    if (!rect) { Fail(); return nullptr; }
    return CreateRectRgn(rect->left,rect->top,rect->right,rect->bottom);
}
int WINAPI SelectClipRgn(HDC handle, HRGN region) {
    std::lock_guard<std::recursive_mutex> lock(state.mutex); auto* dc = Get<DC>(handle,Kind::DC);
    if (!dc) return 0;
    if (!region) { dc->clip.reset(); return 2; }
    auto* value = Get<Region>(region,Kind::Region); if (!value) return 0;
    dc->clip = value->rect;
    return value->rect.right > value->rect.left && value->rect.bottom > value->rect.top ? 2 : 1;
}
int WINAPI GetClipRgn(HDC handle, HRGN region) {
    std::lock_guard<std::recursive_mutex> lock(state.mutex);
    auto* dc = Get<DC>(handle,Kind::DC); auto* value = Get<Region>(region,Kind::Region);
    if (!dc || !value) return -1;
    if (!dc->clip) return 0;
    value->rect = *dc->clip; return 1;
}
int WINAPI GetRgnBox(HRGN region, LPRECT rect) {
    std::lock_guard<std::recursive_mutex> lock(state.mutex); auto* value = Get<Region>(region,Kind::Region);
    if (!value || !rect) { Fail(); return 0; }
    *rect = value->rect;
    return rect->right > rect->left && rect->bottom > rect->top ? 2 : 1;
}
BOOL WINAPI StretchBlt(HDC destHandle, int x, int y, int width, int height,
                       HDC sourceHandle, int sx, int sy, int sw, int sh, DWORD operation) {
    std::lock_guard<std::recursive_mutex> lock(state.mutex);
    auto* dest = Get<DC>(destHandle,Kind::DC); auto* source = Get<DC>(sourceHandle,Kind::DC);
    if (!dest || !source) return FALSE;
    if (operation != SRCCOPY) return Fail(50);
    if (width <= 0 || height <= 0 || sw <= 0 || sh <= 0 || sx < 0 || sy < 0 ||
        std::int64_t(sx)+sw > source->bitmap->width || std::int64_t(sy)+sh > source->bitmap->height) return Fail();
    try {
        // Snapshot also makes overlapping copies within one bitmap deterministic.
        std::vector<std::uint32_t> pixels(std::size_t(sw)*sh);
        for (int row = 0; row < sh; ++row)
            std::copy_n(source->bitmap->pixels.data()+std::size_t(sy+row)*source->bitmap->width+sx, sw, pixels.data()+std::size_t(row)*sw);
        const RECT clip = Bounds(*dest);
        const auto left = std::max<std::int64_t>(x,clip.left), top = std::max<std::int64_t>(y,clip.top);
        const auto right = std::min<std::int64_t>(std::int64_t(x)+width,clip.right), bottom = std::min<std::int64_t>(std::int64_t(y)+height,clip.bottom);
        for (std::int64_t py = top; py < bottom; ++py)
            for (std::int64_t px = left; px < right; ++px)
                dest->bitmap->pixels[std::size_t(py)*dest->bitmap->width+std::size_t(px)] = pixels[std::size_t((py-y)*sh/height)*sw+std::size_t((px-x)*sw/width)];
        return TRUE;
    } catch (const std::bad_alloc&) { return Fail(8); }
}
HANDLE WINAPI LoadImageA(HINSTANCE instance, LPCSTR name, UINT type, int width, int height, UINT flags) {
    if (instance || !name || reinterpret_cast<std::uintptr_t>(name) <= 0xffff || type != IMAGE_BITMAP ||
        width || height || (flags & ~(LR_LOADFROMFILE | LR_CREATEDIBSECTION)) || !(flags & LR_LOADFROMFILE)) { Fail(50); return nullptr; }
    std::lock_guard<std::recursive_mutex> lock(state.mutex);
    try {
        const std::filesystem::path requested(fl_port::normalize_path_separators(name));
        const auto base = requested.is_absolute() ? requested.root_path() : std::filesystem::current_path();
        const auto path = fl_port::resolve_path_case_insensitive(base, requested.is_absolute() ? requested.relative_path().string() : requested.string());
        if (!path) { Fail(2); return nullptr; }
        std::ifstream input(*path,std::ios::binary);
        unsigned char header[54];
        if (!input.read(reinterpret_cast<char*>(header),sizeof(header)) || header[0] != 'B' || header[1] != 'M') { Fail(13); return nullptr; }
        auto u16 = [](const unsigned char* p) { return unsigned(p[0]) | (unsigned(p[1]) << 8); };
        auto u32 = [](const unsigned char* p) { return unsigned(p[0]) | (unsigned(p[1]) << 8) | (unsigned(p[2]) << 16) | (unsigned(p[3]) << 24); };
        const auto offset = u32(header+10), dibSize = u32(header+14), compression = u32(header+30);
        const auto w = std::int32_t(u32(header+18)), h = std::int32_t(u32(header+22));
        const unsigned bits = u16(header+28);
        if (dibSize < 40 || dibSize > 0xfffffff0u || offset < 14+dibSize || u16(header+26) != 1 ||
            w <= 0 || h == 0 || h == std::numeric_limits<std::int32_t>::min() || compression || (bits != 24 && bits != 32)) { Fail(50); return nullptr; }
        const auto rows = h < 0 ? -h : h;
        const std::uint64_t stride = ((std::uint64_t(w)*bits+31)/32)*4;
        input.seekg(0,std::ios::end);
        const auto length = input.tellg();
        if (length < 0 || std::uint64_t(length) < std::uint64_t(offset)+stride*rows) { Fail(13); return nullptr; }
        auto bitmap = MakeBitmap(w,rows); if (!bitmap) return nullptr;
        std::vector<unsigned char> row(std::size_t(stride),0);
        input.seekg(offset,std::ios::beg);
        for (int iy = 0; iy < rows; ++iy) {
            if (!input.read(reinterpret_cast<char*>(row.data()),row.size())) { Fail(13); return nullptr; }
            const int y = h < 0 ? iy : rows-1-iy;
            for (int x = 0; x < w; ++x)
                bitmap->pixels[std::size_t(y)*w+x] = unsigned(row[(bits/8)*x]) | (unsigned(row[(bits/8)*x+1]) << 8) | (unsigned(row[(bits/8)*x+2]) << 16);
        }
        return Register(bitmap);
    } catch (const std::exception&) { Fail(8); return nullptr; }
}
} // extern "C"
