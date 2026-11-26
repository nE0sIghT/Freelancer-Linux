// Independent full configuration and controlling-lifetime acceptance; no game data.
#include "dacom.h"
#include "engine/engbase.h"
#include "system.h"
#include "linux_port/module_loader.h"
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <unistd.h>
#include <string>
#include <vector>
#include <cstring>

static void require(bool ok, const char* reason) {
    if (!ok) { std::fprintf(stderr, "engine aggregation: %s\n", reason); std::abort(); }
}
static void write_boned_part_without_fractions(const std::filesystem::path& path)
{
    // UTF archive containing a bone and an empty MultiLevel directory.
    const std::string names("bone.3db\0MultiLevel\0unused.3db\0Bone to root\0", 44);
    constexpr unsigned tree = 0x38;
    const unsigned strings = tree + 5 * 12;
    const unsigned data = (strings + 4 + names.size() + 3) & ~3u;
    std::vector<unsigned char> bytes(data + 48, 0);
    auto put = [&](unsigned offset, unsigned value) {
        for (unsigned i = 0; i < 4; ++i)
            bytes[offset + i] = static_cast<unsigned char>(value >> (8 * i));
    };
    put(0, 0x20465455); put(4, 0x101); put(8, tree); put(0x14, 12);
    put(0x18, strings); put(0x24, data);
    put(tree, 0x80000000); put(tree + 4, 12); put(tree + 8, 3);
    put(tree + 12, 0x80000000); put(tree + 16, 48);
    put(tree + 20, 1);
    put(tree + 24, 0x80000000u | 9u); put(tree + 28, 0); put(tree + 32, 0);
    put(tree + 36, 20); put(tree + 44, 0);
    put(tree + 48, 31); put(tree + 52, 0); put(tree + 56, 48);
    std::memcpy(bytes.data() + strings + 4, names.data(), names.size());
    const float identity[12] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 1};
    std::memcpy(bytes.data() + data, identity, sizeof(identity));
    std::ofstream stream(path, std::ios::binary);
    stream.write(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    require(stream.good(), "write synthetic bone archive");
}
static void check_part_load_recovery(IDeformable* deform)
{
    char temporary[] = "/tmp/fl-deformable-parts-XXXXXX";
    require(mkdtemp(temporary) != nullptr, "unique part fixture directory");
    const std::filesystem::path root(temporary);
    const auto body = root / "body.3d";
    const auto bone = body / "bone01.3db";
    std::filesystem::create_directories(bone);
    const float boneToRoot[12]{1, 0, 0, 0, 1, 0, 0, 0, 1};
    {
        std::ofstream stream(bone / "Bone to root", std::ios::binary);
        stream.write(reinterpret_cast<const char*>(boneToRoot), sizeof(boneToRoot));
        require(stream.good(), "write synthetic bone");
    }

    const std::string bodyPath = body.string();
    const std::string missingPath = (root / "missing.3d").string();
    FDeformLodDesc lods[2]{};
    FDeformPartDesc parts[2]{};
    for (int n = 0; n < 2; ++n) {
        parts[n].LodCount = 1;
        parts[n].Lods = &lods[n];
        parts[n].LodLimit = 0xffffffffu;
    }
    parts[0].Path = missingPath.c_str();
    parts[1].Path = bodyPath.c_str();
    struct PartTable {
        int count;
        FDeformPartDesc* parts;
    } table{2, parts};

    void* instance = nullptr;
    require(deform->Create(&instance, reinterpret_cast<int*>(&table), nullptr, nullptr, nullptr) ==
                GR_GENERIC && instance == nullptr,
            "missing part rejects the entire body");
    require(parts[0].LodCount == 1, "failed load preserves the part descriptor");

    table.count = 1;
    parts[0].Path = bodyPath.c_str();
    require(deform->Create(&instance, reinterpret_cast<int*>(&table), nullptr, nullptr, nullptr) ==
                GR_GENERIC && instance == nullptr,
            "a body without a readable skeleton is rejected");
    require(parts[0].LodCount == 1, "empty skeleton preserves the part descriptor");

    const auto noFractions = root / "no-fractions.3d";
    write_boned_part_without_fractions(noFractions);
    const std::string noFractionsPath = noFractions.string();
    parts[0].Path = noFractionsPath.c_str();
    parts[0].LodCount = 1;
    instance = nullptr;
    require(deform->Create(&instance, reinterpret_cast<int*>(&table), nullptr, nullptr, nullptr) ==
                GR_GENERIC && instance == nullptr,
            "a part with missing fractions is rejected");
    std::filesystem::remove_all(root);
}

int main(int argc, char** argv) {
    require(argc == 2, "module directory");
    const auto modules = std::filesystem::absolute(argv[1]);
    auto dacom = fl_port::load_module(modules / "libdacom.so"); require(bool(dacom), "actual DACOM");
    auto* manager = DACOM_Acquire(); require(manager, "component manager");
    std::filesystem::current_path(modules);
    const auto config = (modules / "DACOM.INI").string();
    require(manager->SetINIConfig(config.c_str(), 0) == GR_OK, "original full DACOM configuration");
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
    require(system->LoadSystemComponents() == GR_OK, "original system component group");
    for (unsigned iteration = 0; iteration != 3; ++iteration) {
        AGGDESC engine_desc{sizeof(AGGDESC), "Engine"};
        IEngine* engine{};
        require(manager->CreateInstance(&engine_desc, reinterpret_cast<void**>(&engine)) == GR_OK &&
            engine, "actual engine creation");
        require(engine->LoadEngineComponents(system) == GR_OK, "full actual engine component walk");
        IDAComponent* held[4]{};
        const char* iids[]{Iids::Hardpoint, Iids::Deformable, Iids::Renderer2, Iids::FLAppearance};
        for (unsigned i = 0; i != 4; ++i) {
            const auto before = engine->AddRef(); engine->Release();
            require(engine->QueryInterface(iids[i], reinterpret_cast<void**>(&held[i])) == GR_OK &&
                held[i], "actual initialized engine facet");
            const auto after = engine->AddRef(); engine->Release();
            require(after == before + 1, "successful facet query retains controlling engine");
            IEngine* identity{};
            require(held[i]->QueryInterface(Iids::Engine, reinterpret_cast<void**>(&identity)) == GR_OK &&
                identity == engine, "facet preserves controlling engine identity");
            identity->Release();
            const auto added = held[i]->AddRef();
            require(added > 1 && held[i]->Release() == added - 1, "balanced delegated facet reference");
        }
        if (iteration == 0)
            check_part_load_recovery(static_cast<IDeformable*>(held[1]));
        // The caller releases its engine reference while all four facets remain live.
        require(engine->Release() >= 4, "held facets keep the engine alive");
        for (auto* facet : held) {
            IEngine* identity{};
            require(facet->QueryInterface(Iids::Engine, reinterpret_cast<void**>(&identity)) == GR_OK &&
                identity == engine, "facet remains valid after caller releases engine");
            identity->Release(); facet->Release();
        }
    }
    system->Release();
    require(manager->Shutdown() == GR_OK, "ordinary component shutdown");
    fl_port::unload_module(*dacom);
    std::puts("full configuration and repeated controlling-facet lifetime passed");
}
