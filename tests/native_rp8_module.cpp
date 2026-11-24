#include "RP8.h"
#include "linux_port/module_loader.h"
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>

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
    require(argc == 2, "module directory argument");
    const auto directory = std::filesystem::absolute(argv[1]);
    auto dacom = fl_port::load_module(directory / "libdacom.so");
    require(bool(dacom), "load actual DACOM");
    auto* manager = DACOM_Acquire();
    require(manager != nullptr, "actual component manager");
    const auto config = "[DACOM]\nIgnoreDACOMEnv=true\nDllPath=" +
        directory.string() + "\n[Libraries]\nRP8.dll\n";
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
    require(pipeline->Release() == 0, "release actual object through its controller");
    require(manager->Shutdown() == GR_OK, "unregister and unload native module");
    fl_port::unload_module(*dacom);
    std::puts("Native RP8 module factory, facets and lifecycle passed; no GPU startup claimed");
}
