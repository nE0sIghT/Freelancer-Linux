// Independent real Engine/SystemContainer aggregation with no game data.
#include "dacom.h"
#include "engine/engbase.h"
#include "system.h"
#include "linux_port/module_loader.h"
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>

static void require(bool ok, const char* reason) {
    if (!ok) { std::fprintf(stderr, "engine aggregation: %s\n", reason); std::abort(); }
}
int main(int argc, char** argv) {
    require(argc == 2, "module directory");
    const auto modules = std::filesystem::absolute(argv[1]);
    auto dacom = fl_port::load_module(modules / "libdacom.so"); require(bool(dacom), "actual DACOM");
    auto* manager = DACOM_Acquire(); require(manager, "component manager");
    const auto config = "[DACOM]\nIgnoreDACOMEnv=true\nDllPath=" + modules.string() +
        "\n[Libraries]\nReadFile.dll\nx86math.dll\nEngBase.dll\nsystem.dll\n"
        "[System]\n[Engine]\nHardpoint\n";
    require(manager->SetINIConfig(config.c_str(), 2) == GR_OK, "actual factories");
    FAGGDESC14 system_desc{sizeof(FAGGDESC14), "SystemContainer", nullptr, nullptr, 0};
    IDAComponent* system_object{};
    require(manager->CreateInstance(reinterpret_cast<AGGDESC*>(&system_desc),
        reinterpret_cast<void**>(&system_object)) == GR_OK && system_object, "system creation");
    IAggregateComponent* aggregate{};
    require(system_object->QueryInterface(Iids::AggregateComponent,
        reinterpret_cast<void**>(&aggregate)) == GR_OK && aggregate, "system aggregate facet");
    require(aggregate->Initialize() == GR_OK, "system initialization"); aggregate->Release();
    ISystemContainer* system{};
    require(system_object->QueryInterface(Iids::SystemContainer,
        reinterpret_cast<void**>(&system)) == GR_OK && system, "system container interface");
    system_object->Release();
    require(system->LoadSystemComponents() == GR_OK, "empty synthetic system group");
    AGGDESC engine_desc{sizeof(AGGDESC), "Engine"};
    IEngine* engine{};
    require(manager->CreateInstance(&engine_desc, reinterpret_cast<void**>(&engine)) == GR_OK &&
        engine, "original engine creation");
    require(engine->LoadEngineComponents(system) == GR_OK, "actual hardpoint aggregation");
    IHardpoint* hardpoint{};
    require(engine->QueryInterface(Iids::Hardpoint, reinterpret_cast<void**>(&hardpoint)) == GR_OK &&
        hardpoint, "initialized hardpoint survives the engine component walk");
    IEngine* identity{};
    require(hardpoint->QueryInterface(Iids::Engine, reinterpret_cast<void**>(&identity)) == GR_OK &&
        identity, "hardpoint controlling engine interface");
    require(identity == engine, "hardpoint delegates identity to actual engine");
    identity->Release(); hardpoint->Release();
    engine->Release(); system->Release();
    require(manager->Shutdown() == GR_OK, "ordinary component shutdown");
    fl_port::unload_module(*dacom);
    std::puts("actual engine/hardpoint initialization and ownership passed");
}
