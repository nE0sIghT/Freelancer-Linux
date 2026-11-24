#include "dacom.h"
#include "linux_port/module_loader.h"
#include <dlfcn.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

static void require(bool ok, const char* reason)
{
    if (!ok) { std::fprintf(stderr, "dual sound: FAIL %s\n", reason); std::exit(1); }
}
static int __cdecl count_factory(IDAComponent*, const char*, void*, void* value)
{
    ++*static_cast<unsigned*>(value); return 1;
}
int main(int argc, char** argv)
{
    require(argc == 3 || argc == 4, "module directory, order and optional --global");
    const bool global = argc == 4 && std::strcmp(argv[3], "--global") == 0;
    const bool managerFirst = std::strcmp(argv[2], "manager-first") == 0;
    const auto directory = std::filesystem::absolute(argv[1]);
    auto dacom = fl_port::load_module(directory / "libdacom.so");
    require(bool(dacom), "initialize actual DACOM before sound registration");
    auto* manager = DACOM_Acquire();
    require(manager != nullptr, "actual component manager");
    const char* names[] = {managerFirst ? "SoundManager" : "SoundStreamer",
                           managerFirst ? "SoundStreamer" : "SoundManager"};
    std::string configuration = "[DACOM]\nIgnoreDACOMEnv=true\nDllPath=" +
        directory.string() + "\n[Libraries]\n";
    if (!global) for (auto name : names) configuration += std::string(name) + ".dll\n";
    require(manager->SetINIConfig(configuration.c_str(), 2) == GR_OK, "initialize actual module configuration");
    struct Module { void* handle; void (*shutdown)(); };
    std::vector<Module> opened;
    if (global) {
        for (auto name : names) {
            auto path = directory / (std::string("lib") + name + ".so");
            auto* handle = dlopen(path.c_str(), RTLD_NOW | RTLD_GLOBAL);
            if (!handle) { std::fprintf(stderr, "%s\n", dlerror()); return 1; }
            auto initialize = reinterpret_cast<int (*)(void*)>(dlsym(handle, "FL_ModuleInitialize"));
            auto shutdown = reinterpret_cast<void (*)()>(dlsym(handle, "FL_ModuleShutdown"));
            require(initialize && shutdown && initialize(handle) == 1, "actual global module initialize exports");
            opened.push_back({handle, shutdown});
        }
    }
    for (auto name : {"SoundManager", "SoundStreamer"}) {
        unsigned count = 0;
        require(manager->EnumerateComponents(name, count_factory, &count) == GR_OK && count == 1,
                name);
    }
    require(manager->Shutdown() == GR_OK, "release actual registered factories before unloading code");
    for (auto it = opened.rbegin(); it != opened.rend(); ++it) {
        it->shutdown(); require(dlclose(it->handle) == 0, "close actual global module");
    }
    fl_port::unload_module(*dacom);
    std::puts("Actual distinct sound registrations and ordinary teardown passed");
    return 0;
}
