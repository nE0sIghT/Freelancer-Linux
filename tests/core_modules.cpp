#include "dacom.h"
#include "readfile.h"
#include "x86math.h"
#include "../src/EngBase/EngBase.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <unistd.h>

extern "C" int FL_ModuleInitialize(void*);
extern "C" void FL_ModuleShutdown();

static void require(bool condition, const char* message)
{
    if (!condition) { std::fprintf(stderr, "core modules: %s\n", message); std::abort(); }
}

static int __cdecl count_factory(IDAComponent*, const char*, void*, void* context)
{
    ++*static_cast<int*>(context);
    return 1;
}

int main(int argc, char** argv)
{
    require(argc == 2 || argc == 3, "usage: core-modules <module-directory> [game-data-file]");
    require(FL_ModuleInitialize(nullptr) == 1, "DACOM initialization");
    auto* manager = DACOM_Acquire();
    require(manager != nullptr, "DACOM manager");
    const std::string config = std::string("[DACOM]\nIgnoreDACOMEnv=true\nDllPath=") +
        argv[1] + "\n[Libraries]\nReadFile.dll\nx86math.dll\nEngBase.dll\nsystem.dll\n";
    require(manager->SetINIConfig(config.c_str(), 2) >= 0, "INI configuration");
    for (const char* name : {"FileSystem", "3DMathEngine", "Engine", "Animation", "SystemContainer"})
    {
        int count = 0;
        require(manager->EnumerateComponents(name, count_factory, &count) >= 0 && count > 0,
                name);
    }
    AGGDESC unknown{sizeof(AGGDESC), "NoSuchComponent"};
    void* absent = nullptr;
    require(manager->CreateInstance(&unknown, &absent) < 0 && !absent, "unknown factory rejection");
    require(manager->AddLibrary("NoSuchModule.dll") < 0, "missing module rejection");

    FMathDesc math_desc{sizeof(FMathDesc), "3DMathEngine", "x86"};
    I3DMathEngine* math = nullptr;
    require(manager->CreateInstance(reinterpret_cast<AGGDESC*>(&math_desc),
                                  reinterpret_cast<void**>(&math)) >= 0 && math, "math factory");
    const FMatrix scale{{{2, 0, 0}, {0, 3, 0}, {0, 0, 4}}};
    FVector result{};
    require(math->TransformMatrix(result, scale, FVector{1, 2, 3}) >= 0 &&
            result.X == 2 && result.Y == 6 && result.Z == 12, "math vtable transform");
    require(math->Det(scale) == 24, "math determinant");
    math->Release();

    for (const char* factory : {"Animation", "Hardpoint"})
    {
        FAggDesc18 desc{};
        desc.Size = sizeof(desc);
        desc.Name = factory;
        IDAComponent* object = nullptr;
        require(manager->CreateInstance(reinterpret_cast<AGGDESC*>(&desc),
                                       reinterpret_cast<void**>(&object)) >= 0 && object,
                "real animation/hardpoint factory");
        const char* nestedIid = std::strcmp(factory, "Animation") == 0 ? Iids::Channel : Iids::EngineComponent;
        const char* primaryIid = std::strcmp(factory, "Animation") == 0 ? Iids::Animation2 : Iids::Hardpoint;
        IDAComponent* nested = nullptr;
        require(object->QueryInterface(nestedIid, reinterpret_cast<void**>(&nested)) >= 0 && nested && nested != object,
                "native nested facet query");
        IDAComponent* recovered = nullptr;
        require(nested->QueryInterface(primaryIid, reinterpret_cast<void**>(&recovered)) >= 0 && recovered == object,
                "nested facet recovers the actual controlling object");
        recovered->Release();
        nested->Release();
        require(object->Release() == 0, "facet references release the actual object");
    }

    char temp[] = "/tmp/fl-core-modules-XXXXXX";
    require(mkdtemp(temp) != nullptr, "fixture directory");
    const auto file_path = std::filesystem::path(temp) / "Payload.BIN";
    { std::ofstream file(file_path, std::ios::binary); file << "native core fixture"; }
    const std::string requested = (std::filesystem::path(temp) / "payload.bin").string();
    FFileSystemDesc file_desc{};
    file_desc.Size = 0x34;
    file_desc.ComponentName = "FileSystem";
    file_desc.Implementation = "DOS";
    file_desc.Path = requested.c_str();
    file_desc.Access = GENERIC_READ;
    file_desc.ShareMode = FILE_SHARE_READ;
    file_desc.Creation = OPEN_EXISTING;
    file_desc.Field30 = 0xffffffff;
    IFileSystem* file = nullptr;
    require(manager->CreateInstance(reinterpret_cast<AGGDESC*>(&file_desc),
                                   reinterpret_cast<void**>(&file)) >= 0 && file, "DOS file factory");
    char data[32]{};
    unsigned long read = 0;
    require(file->GetSize(0, nullptr) == 19, "DOS file size");
    require(file->Read(0, data, 19, &read, 0) == 1 && read == 19 &&
            std::strcmp(data, "native core fixture") == 0, "DOS file contents");
    const unsigned long mapping = static_cast<unsigned long>(file->CreateMapping(0, 0, 0, 0, 0, 0));
    require(mapping != 0 && mapping != 0xffffffffUL, "actual DOS mapping handle");
    const std::intptr_t view = file->MapFileView(mapping, 4, 0, 0, 19);
    require(view != 0 && view != -1 &&
            std::memcmp(reinterpret_cast<const void*>(view), "native core fixture", 19) == 0,
            "mapping returns an entire readable native address");
    require(file->MapFileView(mapping, 4, 0, 7, 4) == view + 7 &&
            std::memcmp(reinterpret_cast<const void*>(view + 7), "core", 4) == 0,
            "mapping view offset preserves pointer bits");
    require(file->UnmapFileView(mapping) == 1 && file->CloseFile(mapping) == 1,
            "mapping token lifetime cleanup");
    require(file->MapFileView(mapping, 4, 0, 0, 1) == -1,
            "released mapping token is rejected");
    require(file->AddRef() == 2, "hold independent parent reference");
    FFileSystemDesc nested_desc = file_desc;
    nested_desc.Parent = file;
    nested_desc.Extra = 0;
    IFileSystem* nested = nullptr;
    require(manager->CreateInstance(reinterpret_cast<AGGDESC*>(&nested_desc),
                                   reinterpret_cast<void**>(&nested)) >= 0 && nested,
            "nested DOS factory");
    require(nested->Release() == 0, "nested child final release");
    require(file->AddRef() == 3, "nested child balances one parent reference");
    file->Release();
    file->Release();
    file->Release();
    std::filesystem::remove_all(temp);

    if (argc == 3)
    {
        file_desc.Path = argv[2];
        file = nullptr;
        require(manager->CreateInstance(reinterpret_cast<AGGDESC*>(&file_desc),
                                       reinterpret_cast<void**>(&file)) >= 0 && file,
                "user DATA file factory");
        const unsigned long size = file->GetSize(0, nullptr);
        require(size != 0xffffffff && size > 0, "user DATA file size");
        const unsigned long amount = size < sizeof(data) ? size : sizeof(data);
        read = 0;
        require(file->Read(0, data, amount, &read, 0) == 1 && read == amount,
                "user DATA file read");
        file->Release();
        std::printf("User DATA read passed: %s (%lu bytes; read %lu)\n", argv[2], size, read);
    }

    require(manager->RemoveLibrary("x86math.dll") >= 0, "configured module identity on removal");
    int count = 0;
    manager->EnumerateComponents("3DMathEngine", count_factory, &count);
    require(count == 0, "unloaded math factory removed");
    require(manager->AddLibrary("x86math.dll") >= 0, "module reload");
    math = nullptr;
    require(manager->CreateInstance(reinterpret_cast<AGGDESC*>(&math_desc),
                                  reinterpret_cast<void**>(&math)) >= 0 && math, "reloaded factory");
    require(math->Det(scale) == 24, "reloaded math vtable");
    math->Release();
    require(manager->Shutdown() >= 0, "manager shutdown");
    FL_ModuleShutdown();
    std::puts("Native DACOM + ReadFile + x86math + EngBase + system integration passed");
}
