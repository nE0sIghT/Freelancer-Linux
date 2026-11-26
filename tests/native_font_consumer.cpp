#include "DALib.h"
#include "RP8.h"
#include "dacom.h"
#include "dacom_iids.h"
#include "font_atlas.h"
#include "font_imp.h"
#include "font_string.h"
#include "game_options.h"
#include "globals.h"
#include "linux_port/module_loader.h"
#include "pixel_format.h"
#include "render/IRenderPipeline.h"
#include "screen_quad_state.h"
#include "win3d_immediate.h"

#include <SDL3/SDL.h>

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>

namespace
{
    void require(bool condition, const char* message)
    {
        if (!condition) {
            std::fprintf(stderr, "native font consumer: %s\n", message);
            std::abort();
        }
    }

    unsigned long crc32_font_key()
    {
        return static_cast<unsigned long>(DACOM_CRC::GetCRC32("font"));
    }

    void query_facet(IRenderPipeline* pipeline, const char* iid, IDAComponent** out)
    {
        IDAComponent* facet = nullptr;
        require(pipeline->QueryInterface(iid, reinterpret_cast<void**>(&facet)) == GR_OK && facet,
                "query actual RP8 facet");
        *out = facet;
    }

    void release_facet(IDAComponent* facet, const char* name)
    {
        if (facet != nullptr) {
            require(facet->Release() >= 0, name);
        }
    }
}

int main(int argc, char** argv)
{
    require(argc == 2, "module directory argument");
    const auto directory = std::filesystem::absolute(argv[1]);

    auto dacom = fl_port::load_module(directory / "libdacom.so");
    require(bool(dacom), "load actual DACOM");
    auto* manager = DACOM_Acquire();
    require(manager != nullptr, "actual component manager");

    const std::string config = "[DACOM]\nIgnoreDACOMEnv=true\nDllPath=" + directory.string() +
        "\n[Libraries]\nReadFile.dll\nx86math.dll\nRP8.dll\n"
        "[NativeRP8Acceptance]\nFPU_PRESERVE=1\nLOCKABLE_BACKBUFFER=1\n";
    require(manager->SetINIConfig(config.c_str(), 2) == GR_OK,
            "load actual RP8 with strict native dependency closure");

    FRp8AggDesc descriptor{sizeof(FRp8AggDesc), kRp8ComponentName, nullptr, nullptr,
                           "NativeRP8Acceptance"};
    IRenderPipeline* pipeline = nullptr;
    require(manager->CreateInstance(reinterpret_cast<AGGDESC*>(&descriptor),
                                    reinterpret_cast<void**>(&pipeline)) == GR_OK && pipeline,
            "create actual native RP8 object");

    IAggregateComponent* aggregate = nullptr;
    require(pipeline->QueryInterface(Iids::AggregateComponent,
                                     reinterpret_cast<void**>(&aggregate)) == GR_OK && aggregate,
            "actual RP8 aggregate facet");
    require(aggregate->Initialize() == GR_OK, "actual RP8 property/math initialization");
    aggregate->Release();
    require(pipeline->Startup(nullptr) == GR_OK, "actual RP8 Startup");

    unsigned modes = 0;
    require(pipeline->GetDisplayModeCount(&modes) == GR_OK && modes, "actual RP8 display modes");

    WNDCLASSA klass{};
    klass.lpszClassName = "native-font-consumer";
    klass.lpfnWndProc = DefWindowProcA;
    require(RegisterClassA(&klass) != 0, "register real window class");
    HWND window = CreateWindowExA(0, klass.lpszClassName, "native font consumer", WS_VISIBLE, 20,
                                  20, 640, 480, nullptr, nullptr, nullptr, nullptr);
    require(window != nullptr, "actual SDL window");

    FRp8Mode mode{};
    mode.Field00 = -1;
    mode.Width = 640;
    mode.Height = 480;
    mode.Format = -1;
    mode.WantedZ = 16;
    mode.WantedStencil = 0;
    mode.Interval = 1;
    mode.BufferCount = 2;
    require(pipeline->CreateBuffers(window, reinterpret_cast<int*>(&mode), nullptr) == GR_OK,
            "actual RP8 CreateBuffers 640x480");

    std::vector<unsigned char> raw(offsetof(FClientCommandLine, Buffer), 0);
    std::memset(raw.data(), 0, raw.size());
    auto* command_line = reinterpret_cast<FClientCommandLine*>(raw.data());
    LoadStartupConfig(&g_display, command_line);
    require(GetGameOption(kGameOptText) != 0, "startup config enables the TEXT option");

    IDAComponent* pipe_component = nullptr;
    IDAComponent* draw_facet = nullptr;
    IDAComponent* ib_facet = nullptr;
    IDAComponent* vb_facet = nullptr;
    IDAComponent* vb_manager_facet = nullptr;
    query_facet(pipeline, Iids::RenderPipeline8B, &pipe_component);
    query_facet(pipeline, Iids::RPDraw, &draw_facet);
    query_facet(pipeline, Iids::RPIndexBuffer, &ib_facet);
    query_facet(pipeline, Iids::RPVertexBuffer, &vb_facet);
    query_facet(pipeline, Iids::VertexBufferManager, &vb_manager_facet);

    DALib::Pipeline = static_cast<IRenderPipeline*>(pipe_component);
    DALib::RPDraw = static_cast<IRPDraw*>(draw_facet);
    DALib::RPIndexBuffer = static_cast<IRPIndexBuffer*>(ib_facet);
    DALib::RPVertexBuffer = static_cast<IRPVertexBuffer*>(vb_facet);
    DALib::VertexBuffer = static_cast<IVertexBufferManager*>(vb_manager_facet);

    require(DALib::Pipeline == pipeline || DALib::Pipeline != nullptr,
            "DALib pipeline facet acquired");
    require(DALib::RPDraw != nullptr && DALib::RPIndexBuffer != nullptr &&
                DALib::RPVertexBuffer != nullptr && DALib::VertexBuffer != nullptr,
            "all DALib render facets acquired");

    Win3DSetViewportRect(0, 0, static_cast<int>(G_RenderSurfaceWidth),
                         static_cast<int>(G_RenderSurfaceHeight), "native_font_consumer.cpp", __LINE__);
    require(pipeline->SetPipelineState(8, 0xff000000) == GR_OK &&
            pipeline->SetPipelineState(9, 0x3f800000) == GR_OK &&
            pipeline->ClearBuffers(1, nullptr) == GR_OK,
            "clear actual RP8 target black");
    require(pipeline->SetRenderState(D3DRS_LIGHTING, FALSE) == GR_OK &&
            pipeline->SetRenderState(D3DRS_ZENABLE, FALSE) == GR_OK &&
            pipeline->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE) == GR_OK &&
            pipeline->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_DISABLE) == GR_OK,
            "configure actual RP8 UI drawing states");

    std::uint32_t baseline[5]{};
    require(pipeline->LockBuffer(baseline) == GR_OK && baseline[0] == 640 && baseline[1] == 480 &&
            baseline[2] >= 640 * 4u && baseline[3],
            "baseline framebuffer lock");
    const auto* baseline_pixels = reinterpret_cast<const unsigned char*>(baseline[3]);
    unsigned long baseline_nonblack = 0;
    for (unsigned y = 0; y < 480; ++y) {
        const auto* row = baseline_pixels + y * baseline[2];
        for (unsigned x = 0; x < 640; ++x) {
            const auto* pixel = row + x * 4u;
            if (pixel[0] > 8u || pixel[1] > 8u || pixel[2] > 8u) {
                ++baseline_nonblack;
            }
        }
    }
    require(pipeline->UnlockBuffer() == GR_OK, "baseline framebuffer unlock");
    require(baseline_nonblack == 0, "baseline framebuffer is black before paint");

    FontDeviceReset();
    require(G_FontLayoutGeneration != 0, "font layout generation advanced");

    FontImp font;
    FFontDesc desc{};
    desc.Face = "DejaVu Sans";
    desc.FixedHeight = 0.04f;
    desc.bBold = false;
    desc.bItalic = false;
    desc.bUnderline = false;
    require(font.Init(desc), "FontImp::Init(DejaVu Sans)");
    require(font.GetLineHeight() > 0, "FontImp reports a positive line height");

    int before[2]{}, after[2]{};
    font.MeasureString(before, L"Freelancer", -1);
    const auto height = G_RenderSurfaceHeight;
    G_RenderSurfaceHeight = 3000000;
    FontDeviceReset();
    font.MeasureString(after, L"Freelancer", -1);
    require(font.Slot03() && before[0] == after[0] && before[1] == after[1],
            "an unavailable font size preserves the last usable face");
    G_RenderSurfaceHeight = height;
    FontDeviceReset();

    auto* child = new FontStringChild();
    child->BindFont(&font);
    const wchar_t text[] = L"A\u0410\u0394";
    child->SetText(text);
    unsigned white = 0xffffffffu;
    child->SetColor(&white);
    child->SetShadow(0);

    int size[2]{};
    child->GetSize(size);
    require(size[0] > 0 && size[1] > 0, "FontString measures a nonempty Unicode string");
    require(FontAtlasRasterize(child, 0) != 0, "FontAtlasRasterize returns success");

    FFontAtlasPage* page = child->GlyphHead_;
    require(page != nullptr, "FontString has an atlas page grid");

    int format = 0;
    unsigned int tex_w = 0;
    unsigned int tex_h = 0;
    int levels = 0;
    require(DALib::Pipeline->GetTextureFormat(page->Texture, &format) == GR_OK, "get texture format");
    require(format == 6, "texture uses A1R5G5B5");
    require(DALib::Pipeline->GetTextureDim(page->Texture, &tex_w, &tex_h, &levels) == GR_OK &&
            levels == 1 && tex_w == page->PageW && tex_h == page->PageH,
            "texture dimensions match atlas page");

    unsigned long lock[5]{};
    lock[4] = static_cast<unsigned long>(PixelFormatFromD3D(0));
    require(DALib::Pipeline->LockTexture(page->Texture, 0, lock) == GR_OK && lock[2] >= tex_w * 2u &&
            reinterpret_cast<void*>(lock[3]) != nullptr,
            "lock actual RP8 font atlas texture");

    unsigned long nonzero16 = 0;
    unsigned long alpha_bit = 0;
    unsigned long malformed_alpha = 0;
    const auto* locked = reinterpret_cast<const unsigned char*>(static_cast<std::uintptr_t>(lock[3]));
    for (unsigned y = 0; y < page->UsedH; ++y) {
        const auto* row = locked + y * lock[2];
        const auto* pixels = reinterpret_cast<const unsigned short*>(row);
        for (unsigned x = 0; x < page->UsedW; ++x) {
            const unsigned short pixel = pixels[x];
            if (pixel != 0) {
                ++nonzero16;
                if ((pixel & 0x8000u) != 0) {
                    ++alpha_bit;
                } else {
                    ++malformed_alpha;
                }
            }
        }
    }
    require(DALib::Pipeline->UnlockTexture(page->Texture, 0) == GR_OK,
            "unlock actual RP8 font atlas texture");
    require(nonzero16 > 64 && alpha_bit > 64 && malformed_alpha == 0,
            "A1R5G5B5 atlas contains independent nonempty glyph pixels with alpha");

    FontAtlasSetMaterialKey(crc32_font_key());
    FontAtlasSetDrawColor(0xffffffffu);

    FFontStringDrawOrigin origin{10.0f, 10.0f, 0.0f};
    require(pipeline->BeginScene() == GR_OK, "begin actual RP8 scene");
    child->Paint(&origin, nullptr, nullptr);
    ScreenQuadFlush(pipeline, G_ScreenQuadCurrentListKey);
    require(pipeline->EndScene() == GR_OK, "end actual RP8 scene");

    std::uint32_t buffer[5]{};
    require(pipeline->LockBuffer(buffer) == GR_OK && buffer[0] == 640 && buffer[1] == 480 &&
            buffer[2] >= 640 * 4u && buffer[3],
            "actual RP8 framebuffer readback");
    const auto* pixels = reinterpret_cast<const unsigned char*>(buffer[3]);
    unsigned long visible = 0;
    for (unsigned y = 10; y < 10 + page->UsedH; ++y) {
        const auto* row = pixels + y * buffer[2];
        for (unsigned x = 10; x < 10 + page->UsedW; ++x) {
            const auto* pixel = row + x * 4u;
            if (pixel[0] > 8u || pixel[1] > 8u || pixel[2] > 8u) {
                ++visible;
            }
        }
    }
    require(pipeline->UnlockBuffer() == GR_OK, "unlock actual RP8 framebuffer");
    require(visible > 64, "actual ScreenQuad flush renders glyph pixels to the RP8 target");

    require(pipeline->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE) == GR_OK,
            "restore actual RP8 alpha blend");

    const int remaining_refs = child->Release();
    require(remaining_refs < 1, "FontStringChild release drops its reference");

    FontAtlasReleasePagePool();
    ScreenQuadResetDrawBatchCache();
    FontAtlasReleaseScratch();

    require(pipeline->DestroyGpuResources() == GR_OK, "actual RP8 destroy resources");
    require(pipeline->ShutdownPipeline() == GR_OK, "actual RP8 ShutdownPipeline");

    release_facet(pipe_component, "release pipeline facet");
    release_facet(draw_facet, "release RPDraw facet");
    release_facet(ib_facet, "release RPIndexBuffer facet");
    release_facet(vb_facet, "release RPVertexBuffer facet");
    release_facet(vb_manager_facet, "release VertexBufferManager facet");
    require(pipeline->Release() == 0, "release actual RP8 object through its controller");
    require(manager->Shutdown() == GR_OK, "unregister and unload native module");
    fl_port::unload_module(*dacom);
    DestroyWindow(window);
    SDL_Quit();

    std::puts("native font consumer passed: FontImp, FontStringChild, FontAtlas A1R5G5B5, "
              "ScreenQuad flush and RP8 readback");
    std::fflush(stdout);
    return 0;
}
