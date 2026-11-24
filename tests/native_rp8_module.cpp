#include "RP8.h"
#include "linux_port/module_loader.h"
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <SDL3/SDL.h>
#include <cstdint>
#include <cstring>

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
        WNDCLASSA klass{};klass.lpszClassName="actual-rp8-frame";klass.lpfnWndProc=DefWindowProcA;
        require(RegisterClassA(&klass)!=0,"register real window class");
        HWND window=CreateWindowExA(0,klass.lpszClassName,"actual RP8",WS_VISIBLE,20,20,64,64,nullptr,nullptr,nullptr,nullptr);
        require(window!=nullptr,"actual SDL window");
        FRp8Mode mode{};mode.Field00=-1;mode.Width=64;mode.Height=64;mode.Format=-1;
        mode.WantedZ=16;mode.WantedStencil=0;mode.BufferCount=2;
        require(pipeline->CreateBuffers(window,reinterpret_cast<int*>(&mode),nullptr)==GR_OK,"actual RP8 CreateBuffers");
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
        require(pipeline->BeginScene() == GR_OK, "actual RP8 BeginScene");
        require(pipeline->DrawPrimitive(D3DPT_TRIANGLELIST, D3DFVF_XYZRHW | D3DFVF_DIFFUSE,
                triangle, 3, nullptr) == GR_OK, "draw synthetic geometry through actual RP8");
        require(pipeline->EndScene() == GR_OK, "actual RP8 EndScene");
        std::uint32_t locked[5]{};
        require(pipeline->LockBuffer(locked)==GR_OK,"actual RP8 GPU readback");
        require(locked[0]==64 && locked[1]==64 && locked[2]>=256 && locked[3],"actual RP8 readback shape");
        const auto* pixel=reinterpret_cast<const unsigned char*>(locked[3]);
        require(pixel[0]==0x56 && pixel[1]==0x34 && pixel[2]==0x12,"actual RP8 rendered clear pixel");
        const auto* foreground = pixel + 16 * locked[2] + 16 * 4;
        require(foreground[0] == 0 && foreground[1] == 255 && foreground[2] == 0,
                "actual RP8 triangle pixel matches expected color");
        require(pipeline->UnlockBuffer()==GR_OK,"actual RP8 UnlockBuffer");
        require(pipeline->SwapBuffers()==GR_OK,"actual RP8 SwapBuffers");
        require(SetWindowPos(window, nullptr, 0, 0, 80, 48, SWP_NOMOVE | SWP_NOZORDER),
                "resize actual SDL window for RP8 reset");
        mode.Width = 80;
        mode.Height = 48;
        require(pipeline->CreateBuffers(window, reinterpret_cast<int*>(&mode), nullptr) == GR_OK,
                "reset actual RP8 device and scratch buffers after resize");
        require(pipeline->SetPipelineState(8, 0xff654321) == GR_OK &&
                pipeline->ClearBuffers(1, nullptr) == GR_OK, "clear resized actual RP8 target");
        require(pipeline->LockBuffer(locked) == GR_OK && locked[0] == 80 && locked[1] == 48 &&
                locked[2] >= 320 && locked[3], "read resized actual RP8 buffer");
        pixel = reinterpret_cast<const unsigned char*>(locked[3]);
        require(pixel[0] == 0x21 && pixel[1] == 0x43 && pixel[2] == 0x65,
                "resized RP8 frame pixel matches expected color");
        require(pipeline->UnlockBuffer() == GR_OK && pipeline->SwapBuffers() == GR_OK,
                "present actual RP8 after resize");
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
