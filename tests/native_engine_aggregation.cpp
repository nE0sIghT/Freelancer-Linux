// Independent real Engine/SystemContainer aggregation with no game data.
#include "dacom.h"
#include "engine/engbase.h"
#include "system.h"
#include "linux_port/module_loader.h"
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>

static void require(bool ok, const char* reason) {
    if (!ok) { std::fprintf(stderr, "engine aggregation: %s\n", reason); std::abort(); }
}

static void check_joint_payload(IEngine* engine) {
    FEngineName name{"synthetic joint", 0x12345678};
    void* archetype = engine->CreateCompoundArchetype(&name);
    require(archetype && archetype != G_InvalidEngineHandle, "create empty archetype");
    void* parent = engine->CreateInstance(archetype, nullptr);
    void* child = engine->CreateInstance(archetype, nullptr);
    require(parent && parent != G_InvalidEngineHandle && child && child != G_InvalidEngineHandle,
            "create real parent and child instances");

    std::array<FEngineJointWord, G_EngineJointPayloadDwords> payload{};
    const float translation[] = {1.5f, -2.0f, 3.25f};
    const float identity[] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    std::memcpy(&payload[4], translation, sizeof(translation));
    std::memcpy(&payload[7], identity, sizeof(identity));
    payload.back() = 0x12345678;
    require(engine->CreateJoint(parent, child, payload.data()) == 1, "create fixed joint");
    require(engine->GetInstanceParent(child) == parent, "fixed joint links the child");
    const auto* relative = engine->GetInstanceRelative(child);
    require(relative && std::memcmp(relative, payload.data(),
        payload.size() * sizeof(FEngineJointWord)) == 0, "fixed joint preserves all 23 words");
    const auto* position = engine->GetInstancePosition(child);
    require(position && position[0] == translation[0] && position[1] == translation[1] &&
            position[2] == translation[2], "fixed joint applies its translation");
    require(engine->DestroyInstance(parent) == GR_OK, "destroy joint and both instances");
    engine->ReleaseHandle(archetype);
}

int main(int argc, char** argv) {
    require(argc == 2, "module directory");
    const auto modules = std::filesystem::absolute(argv[1]);
    auto dacom = fl_port::load_module(modules / "libdacom.so"); require(bool(dacom), "actual DACOM");
    auto* manager = DACOM_Acquire(); require(manager, "component manager");
    const auto config = "[DACOM]\nIgnoreDACOMEnv=true\nDllPath=" + modules.string() +
        "\n[Libraries]\nReadFile.dll\nx86math.dll\nEngBase.dll\nsystem.dll\n"
        "[System]\nProfileParser2\n[Engine]\nHardpoint\n";
    require(manager->SetINIConfig(config.c_str(), 2) == GR_OK, "actual factories");
    FSystemAggDesc system_desc{sizeof(FSystemAggDesc), "SystemContainer", nullptr, nullptr, nullptr};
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
    require(system->LoadSystemComponents() == GR_OK, "load synthetic system group");
    IDAComponent* parser{};
    require(system->QueryInterface(Iids::ProfileParser2,
        reinterpret_cast<void**>(&parser)) == GR_OK && parser,
        "SystemContainer exposes the aggregated profile parser");
    parser->Release();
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
    check_joint_payload(engine);
    engine->Release(); system->Release();
    require(manager->Shutdown() == GR_OK, "ordinary component shutdown");
    fl_port::unload_module(*dacom);
    std::puts("actual engine/hardpoint initialization and ownership passed");
}
