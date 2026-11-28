#include "RP8.h"
#include "TexConvert.h"
#include "linux_port/module_loader.h"
#include "linux_port/movie.h"
#include <cstdio>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <SDL3/SDL.h>
#include <cstdint>
#include <cstring>
#include <vector>

static void require(bool condition, const char* message)
{
    if (!condition) {
        std::fprintf(stderr, "native RP8 module: %s\n", message);
        std::abort();
    }
}

static int __cdecl count_factory(IDAComponent*, const char*, void*, void* context)
{
    ++*static_cast<unsigned*>(context);
    return 1;
}

static void movie_frame_pixels(IRenderPipeline* pipeline)
{
    HMODULE rp8 = GetModuleHandleA("RP8.dll");
    require(rp8 != nullptr, "find active RP8 movie presentation module");
    const auto blit = reinterpret_cast<MovieFrameBlit>(
        GetProcAddress(rp8, "FlRp8BlitMovieFrame"));
    const std::uint8_t frame[] = {
        20, 40, 200, 255, 20, 40, 200, 255,
        20, 40, 200, 255, 20, 40, 200, 255,
    };
    require(blit && blit(pipeline, frame, 4, 1), "upload movie frame to game back buffer");
    FRpLockedRect locked{};
    require(pipeline->LockBuffer(&locked) == GR_OK && locked.Width == 64 && locked.Height == 64 &&
            locked.Pitch >= 256 && locked.Pixels, "read back movie from game back buffer");
    const auto* pixels = reinterpret_cast<const std::uint8_t*>(locked.Pixels);
    const auto* center = pixels + 32 * locked.Pitch + 32 * 4;
    require(center[0] == 20 && center[1] == 40 && center[2] == 200,
            "movie frame color at center of game buffer");
    require(pixels[0] == 0 && pixels[1] == 0 && pixels[2] == 0,
            "movie letterbox is black");
    require(pipeline->UnlockBuffer() == GR_OK, "unlock movie readback");
    require(pipeline->SwapBuffers() == GR_OK, "present movie in original game window");
}

static void movie_frame_sequence(IRenderPipeline* pipeline, HWND window, FRp8Mode& mode)
{
    require(SetWindowPos(window, nullptr, 0, 0, 1024, 768, SWP_NOMOVE | SWP_NOZORDER),
            "size game window for startup movie");
    mode.Width = 1024;
    mode.Height = 768;
    require(pipeline->CreateBuffers(window, reinterpret_cast<int*>(&mode), nullptr) == GR_OK,
            "create the normal startup movie back buffer");
    const auto blit = reinterpret_cast<MovieFrameBlit>(
        GetProcAddress(GetModuleHandleA("RP8.dll"), "FlRp8BlitMovieFrame"));
    require(blit != nullptr, "resolve movie upload");
    std::vector<std::uint8_t> frame(720 * 480 * 4, 255);
    const auto start = std::chrono::steady_clock::now();
    for (unsigned i = 0; i < 24; ++i) {
        frame[0] = static_cast<std::uint8_t>(i);
        require(blit(pipeline, frame.data(), 720, 480) && pipeline->SwapBuffers() == GR_OK,
                "upload and present consecutive movie frames");
    }
    const auto elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - start);
    std::printf("24 movie frames at 1024x768 in %.3f seconds\n", elapsed.count());
    require(blit(pipeline, nullptr, 0, 0), "release streaming movie texture");
}

static void material_pixels(IRenderPipeline* pipeline)
{
    // Exercise the original RP8 resource/state/draw paths, not direct SDK calls.
    // Uniform texels avoid sampling-edge ambiguity; inspect an interior pixel.
    auto state = [pipeline](D3DRENDERSTATETYPE key, int value) {
        require(pipeline->SetRenderState(key, value) == GR_OK, "material render state");
    };
    auto stage = [pipeline](int key, int value) {
        require(pipeline->SetTextureStageState(0, key, value) == GR_OK,
                "material texture-stage state");
    };
    auto clear = [pipeline](unsigned flags = 1) {
        require(pipeline->SetPipelineState(8, 0xff0000ff) == GR_OK &&
                pipeline->SetPipelineState(9, 0x3f800000) == GR_OK &&
                pipeline->ClearBuffers(flags, nullptr) == GR_OK, "material clear color/depth");
    };
    auto pixel = [pipeline](int r, int g, int b, int tolerance, const char* reason,
                           unsigned x = 16, unsigned y = 16) {
        FRpLockedRect locked{};
        require(pipeline->LockBuffer(&locked) == GR_OK && locked.Width == 64 &&
                locked.Height == 64 && locked.Pitch >= 256 && locked.Pixels, "material GPU readback");
        const auto* p = reinterpret_cast<const unsigned char*>(locked.Pixels) +
                        y * locked.Pitch + x * 4;
        const bool matches = std::abs(int(p[2]) - r) <= tolerance &&
                             std::abs(int(p[1]) - g) <= tolerance &&
                             std::abs(int(p[0]) - b) <= tolerance;
        if (!matches) std::fprintf(stderr, "%s: actual RGB %u,%u,%u expected %d,%d,%d\n",
                                  reason, p[2], p[1], p[0], r, g, b);
        require(pipeline->UnlockBuffer() == GR_OK, "unlock material readback");
        require(matches, reason);
    };
    struct TexturedVertex { float x, y, z, rhw; DWORD diffuse; float u, v; };
    const TexturedVertex textured[] = {{8, 8, .5f, 1, 0xffffffff, 0, 0},
                                       {56, 8, .5f, 1, 0xffffffff, 1, 0},
                                       {8, 56, .5f, 1, 0xffffffff, 0, 1}};
    auto drawTexture = [pipeline, &textured]() {
        require(pipeline->BeginScene() == GR_OK, "begin textured RP8 scene");
        require(pipeline->DrawPrimitive(D3DPT_TRIANGLELIST,
                D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1,
                textured, 3, nullptr) == GR_OK, "draw actual RP8 textured primitive");
        require(pipeline->EndScene() == GR_OK, "end textured RP8 scene");
    };
    unsigned format = TexConvert::kA8R8G8B8;
    unsigned alphaClass = 21; // DAA8 starts with A8R8G8B8.
    void* texture = nullptr;
    require(pipeline->CreateTexture(2, 2, &alphaClass, 1, 0, &texture) == GR_OK && texture,
            "create actual RP8 managed texture from DAA8");
    int selectedFormat = 0;
    require(pipeline->GetTextureFormat(texture, &selectedFormat) == GR_OK &&
            selectedFormat == TexConvert::kA8R8G8B8, "DAA8 selects A8R8G8B8");
    unsigned opaqueClass = 15; // DAOP.
    void* opaqueTexture = nullptr;
    require(pipeline->CreateTexture(2, 2, &opaqueClass, 1, 0, &opaqueTexture) == GR_OK && opaqueTexture,
            "create actual RP8 managed texture from DAOP");
    require(pipeline->DestroyTexture(opaqueTexture) == GR_OK, "release DAOP texture");
    const DWORD samples[] = {0x80ff0000, 0x80ff0000, 0x80ff0000, 0x80ff0000};
    require(pipeline->SetTextureLevelData(texture, 0, 2, 2, 8, &format,
            samples, nullptr, nullptr) == GR_OK, "actual RP8 D3DX/TexConvert texture upload");
    require(pipeline->SetTextureStageTexture(0, texture) == GR_OK, "bind actual RP8 texture");
    stage(D3DTSS_COLOROP, D3DTOP_SELECTARG1);
    stage(D3DTSS_COLORARG1, D3DTA_TEXTURE);
    stage(D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
    stage(D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
    stage(D3DTSS_MINFILTER, D3DTEXF_POINT);
    stage(D3DTSS_MAGFILTER, D3DTEXF_POINT);
    clear(); drawTexture();
    pixel(255, 0, 0, 0, "uploaded texture produces red through actual RP8");

    state(D3DRS_ALPHATESTENABLE, TRUE);
    state(D3DRS_ALPHAFUNC, D3DCMP_GREATER);
    state(D3DRS_ALPHAREF, 200);
    clear(); drawTexture();
    pixel(0, 0, 255, 0, "alpha test rejects texture alpha128 against reference200");
    state(D3DRS_ALPHATESTENABLE, FALSE);
    state(D3DRS_ALPHABLENDENABLE, TRUE);
    state(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
    state(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
    clear(); drawTexture();
    pixel(128, 0, 127, 1, "source-alpha texture blending combines red and blue");
    state(D3DRS_ALPHABLENDENABLE, FALSE);
    require(pipeline->SetTextureStageTexture(0, nullptr) == GR_OK &&
            pipeline->DestroyTexture(texture) == GR_OK, "unbind and release actual RP8 texture");
    stage(D3DTSS_COLORARG1, D3DTA_DIFFUSE);
    stage(D3DTSS_ALPHAARG1, D3DTA_DIFFUSE);

    struct Vertex { float x, y, z, rhw; DWORD diffuse, specular; };
    Vertex triangle[] = {{8, 8, .25f, 1, 0xff00ff00, 0xff000000},
                         {56, 8, .25f, 1, 0xff00ff00, 0xff000000},
                         {8, 56, .25f, 1, 0xff00ff00, 0xff000000}};
    constexpr DWORD fvf = D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_SPECULAR;
    state(D3DRS_ZENABLE, D3DZB_TRUE);
    state(D3DRS_ZWRITEENABLE, TRUE);
    state(D3DRS_ZFUNC, D3DCMP_LESS);
    clear(3);
    require(pipeline->BeginScene() == GR_OK &&
            pipeline->DrawPrimitive(D3DPT_TRIANGLELIST, fvf, triangle, 3, nullptr) == GR_OK,
            "draw nearer green primitive into actual RP8 depth buffer");
    for (auto& v : triangle) { v.z = .75f; v.diffuse = 0xffff0000; }
    require(pipeline->DrawPrimitive(D3DPT_TRIANGLELIST, fvf, triangle, 3, nullptr) == GR_OK &&
            pipeline->EndScene() == GR_OK, "draw farther red primitive after nearer green");
    pixel(0, 255, 0, 0, "depth test preserves nearer primitive despite later draw order");
    state(D3DRS_ZENABLE, FALSE);
    state(D3DRS_FOGENABLE, TRUE);
    state(D3DRS_FOGCOLOR, 0xff00ff00);
    state(D3DRS_FOGTABLEMODE, D3DFOG_NONE);
    state(D3DRS_FOGVERTEXMODE, D3DFOG_NONE);
    for (auto& v : triangle) v.specular = 0; // supplied fog factor zero = full fog
    clear();
    require(pipeline->BeginScene() == GR_OK &&
            pipeline->DrawPrimitive(D3DPT_TRIANGLELIST, fvf, triangle, 3, nullptr) == GR_OK &&
            pipeline->EndScene() == GR_OK, "draw pretransformed vertex-fog primitive");
    pixel(0, 255, 0, 0, "vertex fog factor zero produces fog color");
    state(D3DRS_FOGENABLE, FALSE);

    // Native RP8 accepts column-vector affine matrices and flips view-space Z.
    // Identity projection maps this triangle to (8,8), (24,8), (8,24).
    const float identity12[] = {1,0,0, 0,1,0, 0,0,1, 0,0,0};
    const float translated12[] = {1,0,0, 0,1,0, 0,0,1, .5f,0,0};
    const float identity16[] = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
    const float scaleX16[] = {.5f,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
    struct WorldVertex { float x, y, z; DWORD diffuse; };
    const WorldVertex world[] = {{-.75f, .75f, -.5f, 0xffffff00},
                                {-.25f, .75f, -.5f, 0xffffff00},
                                {-.75f, .25f, -.5f, 0xffffff00}};
    auto drawWorld = [pipeline, &world]() {
        require(pipeline->BeginScene() == GR_OK &&
                pipeline->DrawPrimitive(D3DPT_TRIANGLELIST, D3DFVF_XYZ | D3DFVF_DIFFUSE,
                                        world, 3, nullptr) == GR_OK &&
                pipeline->EndScene() == GR_OK, "draw untransformed actual RP8 geometry");
    };
    require(pipeline->SetWorld(identity12) == GR_OK &&
            pipeline->SetView(identity12) == GR_OK &&
            pipeline->SetProjection(identity16) == GR_OK, "set actual RP8 transform caches");
    clear(); drawWorld();
    pixel(255, 255, 0, 0, "identity transforms place yellow world triangle", 12, 12);
    require(pipeline->SetWorld(translated12) == GR_OK, "defer changed world matrix");
    clear(); drawWorld();
    pixel(0, 0, 255, 0, "world translation clears original projected position", 12, 12);
    pixel(255, 255, 0, 0, "world translation shifts triangle sixteen pixels", 28, 12);
    require(pipeline->SetWorld(identity12) == GR_OK &&
            pipeline->SetView(translated12) == GR_OK, "defer changed view matrix");
    clear(); drawWorld();
    pixel(255, 255, 0, 0, "view translation shifts triangle sixteen pixels", 28, 12);
    require(pipeline->SetView(identity12) == GR_OK &&
            pipeline->SetProjection(scaleX16) == GR_OK, "defer changed projection matrix");
    clear(); drawWorld();
    pixel(0, 0, 255, 0, "projection scale removes original triangle position", 12, 12);
    pixel(255, 255, 0, 0, "projection scales triangle about viewport center", 22, 12);
    std::puts("Actual RP8 textures, alpha, depth, fog and transform pixels passed");
}

int main(int argc, char** argv)
{
    require(argc == 2 || (argc == 3 && std::strcmp(argv[2], "--frame") == 0),
            "module directory and optional --frame argument");
    const bool frame = argc == 3;
    const auto directory = std::filesystem::absolute(argv[1]);
    auto dacom = fl_port::load_module(directory / "libdacom.so");
    require(bool(dacom), "load actual DACOM");
    auto* manager = DACOM_Acquire();
    require(manager != nullptr, "actual component manager");
    const auto config = "[DACOM]\nIgnoreDACOMEnv=true\nDllPath=" +
        directory.string() + "\n[Libraries]\n" +
        (frame ? "ReadFile.dll\nx86math.dll\nRP8.dll\n[NativeRP8Acceptance]\n"
                 "FPU_PRESERVE=1\nLOCKABLE_BACKBUFFER=1\n" : "RP8.dll\n");
    require(manager->SetINIConfig(config.c_str(), 2) == GR_OK,
            "load actual RP8 with strict native dependency closure");
    unsigned factories = 0;
    require(manager->EnumerateComponents(kRp8ComponentName, count_factory, &factories) == GR_OK &&
            factories == 1, "register actual DirectX8 factory exactly once");
    FRp8AggDesc descriptor{sizeof(FRp8AggDesc), kRp8ComponentName, nullptr, nullptr,
                          "NativeRP8Acceptance"};
    IRenderPipeline* pipeline = nullptr;
    require(manager->CreateInstance(reinterpret_cast<AGGDESC*>(&descriptor),
                                   reinterpret_cast<void**>(&pipeline)) == GR_OK && pipeline,
            "create actual native RP8 object");
    for (const char* iid : {Iids::RPTexture, Iids::RPDraw, Iids::VertexBufferManager,
                            Iids::GammaControl}) {
        IDAComponent* facet = nullptr;
        require(pipeline->QueryInterface(iid, reinterpret_cast<void**>(&facet)) == GR_OK && facet,
                "query actual adjusted interface facet");
        IRenderPipeline* recovered = nullptr;
        require(facet->QueryInterface(Iids::RenderPipeline8B,
                                     reinterpret_cast<void**>(&recovered)) == GR_OK &&
                recovered == pipeline, "recover canonical pipeline identity");
        recovered->Release();
        facet->Release();
    }
    if (frame) {
        IAggregateComponent* aggregate = nullptr;
        require(pipeline->QueryInterface(Iids::AggregateComponent,
                reinterpret_cast<void**>(&aggregate)) == GR_OK && aggregate,"actual aggregate facet");
        require(aggregate->Initialize() == GR_OK,"actual RP8 property/math initialization");
        aggregate->Release();
        require(pipeline->Startup(nullptr) == GR_OK,"actual RP8 Startup");
        unsigned modes = 0;
        require(pipeline->GetDisplayModeCount(&modes) == GR_OK && modes,"actual RP8 display modes");
        constexpr std::uint32_t sentinel = 0xa5a5a5a5;
        bool found_display_mode = false;
        for (unsigned index = 0; index < modes; ++index) {
            alignas(unsigned long) std::uint32_t record[10];
            for (auto& word : record)
                word = sentinel;
            if (pipeline->GetDisplayModeEnum(index, &record) != GR_OK)
                continue;
            require(record[5] == sentinel && record[9] == sentinel,
                    "display mode leaves storage after five 32-bit fields untouched");
            require(record[0] == index && record[1] > 0 && record[2] > 0 &&
                    record[4] != sentinel, "display mode returns index, dimensions and format");
            found_display_mode = true;
        }
        require(found_display_mode, "at least one display mode can be enumerated");
        FRp8Adapter adapter{};
        require(pipeline->GetDeviceInfo(&adapter) == GR_OK &&
                adapter.ModeCount && adapter.Modes, "read native adapter descriptor");
        WNDCLASSA klass{};klass.lpszClassName="actual-rp8-frame";klass.lpfnWndProc=DefWindowProcA;
        require(RegisterClassA(&klass)!=0,"register real window class");
        HWND window=CreateWindowExA(0,klass.lpszClassName,"actual RP8",WS_VISIBLE,20,20,64,64,nullptr,nullptr,nullptr,nullptr);
        require(window!=nullptr,"actual SDL window");
        FRp8Mode mode{};mode.Field00=-1;mode.Width=64;mode.Height=64;mode.Format=-1;
        mode.WantedZ=16;mode.WantedStencil=0;mode.BufferCount=2;
        require(pipeline->CreateBuffers(window,reinterpret_cast<int*>(&mode),nullptr)==GR_OK,"actual RP8 CreateBuffers");
        alignas(unsigned long) std::uint32_t adapter_words[] = {sentinel, sentinel};
        std::int32_t mode_words[10]{};
        require(pipeline->GetModeBlob(adapter_words, mode_words) == GR_OK,
                "actual RP8 GetModeBlob on primary adapter");
        require(adapter_words[0] == 0 && adapter_words[1] == sentinel,
                "GetModeBlob writes one 32-bit adapter index");
        require(mode_words[2] == 64 && mode_words[3] == 64,
                "GetModeBlob returns active back buffer dimensions");
        D3DLIGHT8 light{};
        light.Type = D3DLIGHT_DIRECTIONAL;
        light.Direction.z = 1.0f;
        D3DLIGHT8 reported_light{};
        require(pipeline->SetLight(&light, &light) == GR_OK &&
                pipeline->GetLight(&light, &reported_light) == GR_OK &&
                reported_light.Type == light.Type && reported_light.Direction.z == 1.0f &&
                pipeline->DestroyLight(&light) == GR_OK,
                "light lookup uses the same handle as registration");
        movie_frame_pixels(pipeline);
        require(pipeline->SetPipelineState(8,0xff123456)==GR_OK,"actual RP8 clear color state");
        require(pipeline->ClearBuffers(1,nullptr)==GR_OK,"actual RP8 ClearBuffers");
        require(pipeline->SetRenderState(D3DRS_LIGHTING, FALSE) == GR_OK,
                "disable lighting through actual RP8 state cache");
        require(pipeline->SetRenderState(D3DRS_ZENABLE, FALSE) == GR_OK,
                "disable depth for synthetic UI triangle");
        require(pipeline->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE) == GR_OK,
                "disable culling through actual RP8");
        require(pipeline->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE) == GR_OK &&
                pipeline->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE) == GR_OK &&
                pipeline->SetRenderState(D3DRS_FOGENABLE, FALSE) == GR_OK,
                "select opaque unfogged synthetic drawing");
        require(pipeline->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1) == GR_OK &&
                pipeline->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_DIFFUSE) == GR_OK &&
                pipeline->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1) == GR_OK &&
                pipeline->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_DIFFUSE) == GR_OK &&
                pipeline->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_DISABLE) == GR_OK,
                "configure actual fixed-function texture stages");
        struct Vertex { float x, y, z, rhw; DWORD diffuse; };
        const Vertex triangle[] = {{8, 8, 0, 1, 0xff00ff00},
                                   {56, 8, 0, 1, 0xff00ff00},
                                   {8, 56, 0, 1, 0xff00ff00}};
        IRPDraw* draw = nullptr;
        IRPVertexBuffer* vertices = nullptr;
        IRPIndexBuffer* indices = nullptr;
        require(pipeline->QueryInterface(Iids::RPDraw, reinterpret_cast<void**>(&draw)) == GR_OK &&
                pipeline->QueryInterface(Iids::RPVertexBuffer,
                    reinterpret_cast<void**>(&vertices)) == GR_OK &&
                pipeline->QueryInterface(Iids::RPIndexBuffer,
                    reinterpret_cast<void**>(&indices)) == GR_OK, "query indexed draw interfaces");
        unsigned int* vertex_buffer = nullptr;
        unsigned int* index_buffer = nullptr;
        require(vertices->CreateVb(D3DFVF_XYZRHW | D3DFVF_DIFFUSE, 3, &vertex_buffer, 0) == GR_OK &&
                indices->CreateIb(3, &index_buffer, 0) == GR_OK, "create synthetic draw buffers");
        void* bits = nullptr;
        unsigned int vertex_offset = 0, index_offset = 0;
        require(vertices->LockVb(vertex_buffer, &vertex_offset, &bits, 3) == GR_OK && bits,
                "lock synthetic vertex buffer");
        std::memcpy(bits, triangle, sizeof(triangle));
        require(vertices->UnlockVb(vertex_buffer) == GR_OK, "unlock synthetic vertex buffer");
        const unsigned short order[] = {0, 1, 2};
        require(indices->CopyIndices(index_buffer, &index_offset, order, 3) == GR_OK &&
                vertices->SelectVb(vertex_buffer) == GR_OK &&
                indices->SelectIb(index_buffer, vertex_offset, 0, 0) == GR_OK,
                "bind synthetic indexed geometry");
        require(pipeline->BeginScene() == GR_OK, "actual RP8 BeginScene");
        require(draw->DrawIndexedPrimitive(D3DPT_TRIANGLELIST, 0, 3, index_offset, 3) == GR_OK,
                "draw synthetic indexed geometry through actual RP8");
        require(pipeline->EndScene() == GR_OK, "actual RP8 EndScene");
        void* vertex_handle = vertex_buffer;
        void* index_handle = index_buffer;
        require(indices->DestroyIb(&index_handle) == GR_OK &&
                vertices->DestroyVb(&vertex_handle) == GR_OK, "free synthetic draw buffers");
        indices->Release();
        vertices->Release();
        draw->Release();
        FRpLockedRect locked{};
        require(pipeline->LockBuffer(&locked)==GR_OK,"actual RP8 GPU readback");
        require(locked.Width==64 && locked.Height==64 && locked.Pitch>=256 && locked.Pixels,"actual RP8 readback shape");
        const auto* pixel=reinterpret_cast<const unsigned char*>(locked.Pixels);
        require(pixel[0]==0x56 && pixel[1]==0x34 && pixel[2]==0x12,"actual RP8 rendered clear pixel");
        const auto* foreground = pixel + 16 * locked.Pitch + 16 * 4;
        require(foreground[0] == 0 && foreground[1] == 255 && foreground[2] == 0,
                "actual RP8 triangle pixel matches expected color");
        require(pipeline->UnlockBuffer()==GR_OK,"actual RP8 UnlockBuffer");
        material_pixels(pipeline);
        require(pipeline->SwapBuffers()==GR_OK,"actual RP8 SwapBuffers");
        require(SetWindowPos(window, nullptr, 0, 0, 80, 48, SWP_NOMOVE | SWP_NOZORDER),
                "resize actual SDL window for RP8 reset");
        mode.Width = 80;
        mode.Height = 48;
        require(pipeline->CreateBuffers(window, reinterpret_cast<int*>(&mode), nullptr) == GR_OK,
                "reset actual RP8 device and scratch buffers after resize");
        require(pipeline->SetPipelineState(8, 0xff654321) == GR_OK &&
                pipeline->ClearBuffers(1, nullptr) == GR_OK, "clear resized actual RP8 target");
        require(pipeline->LockBuffer(&locked) == GR_OK && locked.Width == 80 && locked.Height == 48 &&
                locked.Pitch >= 320 && locked.Pixels, "read resized actual RP8 buffer");
        pixel = reinterpret_cast<const unsigned char*>(locked.Pixels);
        require(pixel[0] == 0x21 && pixel[1] == 0x43 && pixel[2] == 0x65,
                "resized RP8 frame pixel matches expected color");
        require(pipeline->UnlockBuffer() == GR_OK && pipeline->SwapBuffers() == GR_OK,
                "present actual RP8 after resize");
        movie_frame_sequence(pipeline, window, mode);
        require(pipeline->DestroyGpuResources()==GR_OK,"actual RP8 destroy resources");
        require(pipeline->ShutdownPipeline()==GR_OK,"actual RP8 ShutdownPipeline");
        DestroyWindow(window);SDL_Quit();
    }
    require(pipeline->Release() == 0, "release actual object through its controller");
    require(manager->Shutdown() == GR_OK, "unregister and unload native module");
    fl_port::unload_module(*dacom);
    std::puts(frame ? "Actual RP8 Startup/CreateBuffers/clear/readback/Present/shutdown passed"
                    : "Native RP8 module factory/facets/lifecycle passed; no GPU startup claimed");
}
