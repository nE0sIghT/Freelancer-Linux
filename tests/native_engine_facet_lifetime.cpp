// Independent component lifetime acceptance; character DATA checks are opt-in.
#include "common_misc.h"
#include "dacom.h"
#include "engine/engbase.h"
#include "readfile.h"
#include "render/IFLAppearance.h"
#include "render/rendcomp.h"
#include "render/shading.h"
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
#include <cstdint>

static void require(bool ok, const char* reason) {
    if (!ok) { std::fprintf(stderr, "engine aggregation: %s\n", reason); std::abort(); }
}

static void check_archetype_crc_width(IEngine* engine)
{
    constexpr char text[] = "archetype_crc_fixture";
    constexpr std::uint32_t crc = 0x93b6e518;
    constexpr auto crc_offset = offsetof(FEngineName, Crc);
    FEngineName name{text, 0};
    auto* bytes = reinterpret_cast<unsigned char*>(&name);
    std::memset(bytes + crc_offset, 0, sizeof(name) - crc_offset);
    std::memcpy(bytes + crc_offset, &crc, sizeof(crc));
    void* archetype = engine->CreateCompoundArchetype(&name);
    require(archetype && archetype != G_InvalidEngineHandle, "create named archetype");

    constexpr unsigned char guard = 0xa5;
    std::memset(bytes + crc_offset + sizeof(crc), guard, sizeof(name) - crc_offset - sizeof(crc));
    void* found = engine->FindArchetype(&name);
    require(found == archetype, "archetype lookup reads only the four CRC bytes");
    engine->ReleaseHandle(found);

    require(engine->GetArchetypeName(&name, archetype) == &name &&
                name.Text && std::strcmp(name.Text, text) == 0 && name.Crc == crc,
            "archetype name returns text and CRC");
    for (auto i = crc_offset + sizeof(crc); i < sizeof(name); ++i)
        require(bytes[i] == guard, "archetype name leaves the bytes after the CRC intact");
    engine->ReleaseHandle(archetype);
}

static void check_hardpoint_crc_width(IEngine* engine, IHardpoint* hardpoints)
{
    FEngineName name{"hardpoint_crc_fixture", 0x1c34};
    void* archetype = engine->CreateCompoundArchetype(&name);
    require(archetype && archetype != G_InvalidEngineHandle, "create hardpoint archetype");

    constexpr std::uint32_t crc = 0xc3a42785;
    FHardpointKey key{"hp_fixture", 0};
    std::memset(reinterpret_cast<unsigned char*>(&key) + offsetof(FHardpointKey, Crc), 0,
                sizeof(key) - offsetof(FHardpointKey, Crc));
    key.Crc = crc;
    unsigned char data[0x48]{};
    data[0x44] = 0x7b;
    require(hardpoints->AddHardpoint(archetype, &key, data) != 0,
            "add a hardpoint record");

    auto* crc_bytes = reinterpret_cast<unsigned char*>(&key) + offsetof(FHardpointKey, Crc);
    std::memset(crc_bytes, 0xa5, sizeof(key) - offsetof(FHardpointKey, Crc));
    std::memcpy(crc_bytes, &crc, sizeof(crc));
    unsigned char found[sizeof(data)]{};
    require(hardpoints->GetHardpoint(archetype, &key, found) != 0 &&
                std::memcmp(data, found, sizeof(data)) == 0,
            "hardpoint lookup reads only the four CRC bytes");
    const std::uint32_t crc_words[]{crc, 0xa5a5a5a5};
    const char* found_name = hardpoints->FindHardpoint(archetype, crc_words);
    require(found_name && std::strcmp(found_name, key.Name) == 0,
            "bare hardpoint CRC lookup reads a single word");
    engine->ReleaseHandle(archetype);
}

static void check_renderer_result_width(IEngine* engine, IRenderer2* renderer,
                                        IFLAppearance* appearance)
{
    constexpr std::uint32_t guard = 0xa5a5a5a5;
    std::uint32_t flags[]{guard, guard};
    require(renderer->GetArchetypeRootLodSelection(G_InvalidEngineHandle, nullptr, flags) == -1
                && flags[0] == 0 && flags[1] == guard,
            "missing archetype clears exactly one LOD flag word");

    struct Camera : ICamera {
        GENRESULT DACOM_API QueryInterface(const char*, void**) override { return GR_GENERIC; }
        unsigned long DACOM_API AddRef() override { return 1; }
        unsigned long DACOM_API Release() override { return 1; }
        const float* DACOM_API GetPosition() override { return view + 9; }
        const float* DACOM_API GetOrientation() override { return view; }
        const int* DACOM_API GetViewport() override { return nullptr; }
        float DACOM_API GetHalfFovXDeg() override { return 45; }
        float DACOM_API GetFovYDeg() override { return 90; }
        float DACOM_API GetZNear() override { return 1; }
        float DACOM_API GetZFar() override { return 100; }
        float DACOM_API GetAspect() override { return 1; }
        double DACOM_API GetXScaleOverNear() override { return 1; }
        double DACOM_API GetYScaleOverNear() override { return 1; }
        int DACOM_API Project(float*, float*, float*, const float*) override { return 0; }
        void DACOM_API Unproject(float*, float, float) override {}
        int DACOM_API ClassifySphere(const float*, float) override { return 4; }
        const float* DACOM_API GetViewTransform() override { return view; }
        int DACOM_API ProjectVec(float*, const float*) override { return 0; }
        void GetVelocity(float*) override {}
        int SetProperty(const char*, const char*) override { return 0; }
        const float view[12]{1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0};
    } camera;
    FEngineName name{"empty_geometry", 0x7ee2};
    void* archetype = engine->CreateCompoundArchetype(&name);
    require(archetype != G_InvalidEngineHandle, "create empty archetype");
    void* instance = engine->CreateInstance(archetype, nullptr);
    engine->ReleaseHandle(archetype);
    require(instance && instance != G_InvalidEngineHandle, "create empty render instance");
    struct {
        FVisibleGeometryCounts counts;
        std::uint32_t guard;
    } result{{guard, guard, guard}, guard};
    require(appearance->CountVisibleGeometry(&camera, instance, &result.counts) == GR_OK
                && result.counts.Draws == 0 && result.counts.IndexSpan == 0
                && result.counts.Primitives == 0 && result.guard == guard,
            "empty geometry clears three count words");
    require(engine->DestroyInstance(instance) == GR_OK, "destroy empty render instance");
}

static void check_material_group_width(ICOManager* manager, IMaterialLibrary* materials)
{
    char temporary[] = "/tmp/fl-material-group-XXXXXX";
    require(mkdtemp(temporary) != nullptr, "create material fixture directory");
    FFileSystemDesc desc{};
    desc.Size = kFileSystemDescExtendedSize;
    desc.ComponentName = "FileSystem";
    desc.Implementation = "DOS";
    desc.Path = temporary;
    desc.Access = GENERIC_READ;
    desc.ShareMode = FILE_SHARE_READ;
    desc.Creation = OPEN_EXISTING;
    desc.Field30 = 0xffffffff;
    IFileSystem* filesystem = nullptr;
    require(manager->CreateInstance(reinterpret_cast<AGGDESC*>(&desc),
                    reinterpret_cast<void**>(&filesystem)) == GR_OK && filesystem,
            "open material fixture filesystem");
    constexpr std::int32_t guard = 0x12345678;
    std::int32_t group[]{guard, guard};
    require(materials->LoadFromFileSystem(filesystem, group) < GR_OK
                && group[0] == -1 && group[1] == guard,
            "missing material library writes exactly one group ID");
    std::filesystem::create_directory(std::filesystem::path(temporary) / "Material library");
    require(materials->LoadFromFileSystem(filesystem, group) == GR_OK
                && group[0] > 0 && group[1] == guard,
            "loaded material library writes exactly one group ID");
    require(materials->DeleteGroup(group[0]) == GR_OK, "release loaded material group");
    filesystem->Release();
    std::filesystem::remove_all(temporary);

    std::uint32_t count[]{0, guard};
    std::uint32_t slot[]{0, guard};
    require(materials->GetGroupCount(count) == GR_OK && count[0] != 0 && count[1] == guard,
            "group count writes one word");
    require(materials->AllocateGroup(slot) == GR_OK && slot[0] != 0 && slot[1] == guard,
            "group allocation writes one ID");
    const auto allocated = slot[0];
    require(materials->EnumGroup(count[0], slot) == GR_OK &&
                slot[0] == allocated && slot[1] == guard,
            "last group ordinal resolves to the allocated group");
    require(materials->DeleteGroup(static_cast<int>(allocated)) == GR_OK,
            "release allocated material group");

    std::uint32_t value[]{0, guard};
    require(materials->GetGlobalRecordValue(4, value) == GR_OK && value[1] == guard,
            "global material value occupies one word");
    const auto previous = value[0];
    constexpr std::uint32_t testValue = 0xf1234567;
    require(materials->SetGlobalRecordValue(4, &testValue) == GR_OK &&
                materials->GetGlobalRecordValue(4, value) == GR_OK &&
                value[0] == testValue && value[1] == guard,
            "global material flag round trips with all 32 bits");
    require(materials->SetGlobalRecordValue(4, &previous) == GR_OK,
            "restore the global material flag");
}

static void check_material_result_width(IMaterial* material)
{
    constexpr std::uint32_t guard = 0x12345678;
    std::uint32_t result[]{0, guard};
    require(material->GetRenderFlags(result) == GR_OK && result[0] != 0 && result[1] == guard,
            "material render flags occupy one word");
    require(material->GetParameterCount(result) == GR_OK && result[0] == 10 && result[1] == guard,
            "material parameter count occupies one word");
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
    // A discoverable bone directory without its required transform file.
    std::filesystem::create_directories(bone);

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
    FDeformPartTable table{2, parts};

    void* instance = nullptr;
    require(deform->Create(&instance, &table, nullptr, nullptr, nullptr) ==
                GR_GENERIC && instance == nullptr,
            "missing part rejects the entire body");
    require(parts[0].LodCount == 1, "failed load preserves the part descriptor");

    table.Count = 1;
    parts[0].Path = bodyPath.c_str();
    require(deform->Create(&instance, &table, nullptr, nullptr, nullptr) ==
                GR_GENERIC && instance == nullptr,
            "a body without a readable skeleton is rejected");
    require(parts[0].LodCount == 1, "empty skeleton preserves the part descriptor");

    const auto noFractions = root / "no-fractions.3d";
    write_boned_part_without_fractions(noFractions);
    const std::string noFractionsPath = noFractions.string();
    parts[0].Path = noFractionsPath.c_str();
    parts[0].LodCount = 1;
    instance = nullptr;
    require(deform->Create(&instance, &table, nullptr, nullptr, nullptr) ==
                GR_GENERIC && instance == nullptr,
            "a part with missing fractions is rejected");
    std::filesystem::remove_all(root);
}

static void check_character_transform_lifetime(IEngine* engine, IDeformable* deform)
{

    const char* character_data = std::getenv("FL_TEST_CHARACTER_DATA");
    if (!character_data || !*character_data)
        return;
    const std::filesystem::path data(character_data);
    auto make_character = [&](const char* body, const char* head) {
        std::string paths[2]{(data/body).string(), (data/head).string()};
        FDeformLodDesc lods[2][16]{};
        FDeformPartDesc parts[2]{};
        for (int n=0; n<2; ++n) {
            parts[n].Path = paths[n].c_str();
            parts[n].LodCount = 16;
            parts[n].Lods = lods[n];
            parts[n].LodLimit = n == 0 ? 0xffffffffu : 2;
        }
        FDeformPartTable table{2, parts};
        void* actor = nullptr;
        require(deform->Create(&actor, &table, nullptr, nullptr, nullptr) == GR_OK && actor,
                "create actual body and head");
        return actor;
    };
    auto update = [&](void* actor) {
        void* root_instance = G_InvalidEngineHandle;
        require(deform->GetFirstBone(actor, &root_instance) == GR_OK &&
                    root_instance != G_InvalidEngineHandle, "root bone");
        require(engine->UpdateInstance(root_instance, 0, nullptr) == GR_OK,
                "recompose live bone hierarchy");
    };
    for (int i = 0; i < 12; ++i) {
        void* trent = make_character("BODIES/pl_trent_body.dfm", "HEADS/pi_pirate5_head.dfm");
        void* juni = make_character("BODIES/li_hatcher_body.dfm", "HEADS/pl_female4_head.dfm");
        for (int k = 0; k < 20; ++k) {
            update(trent);
            update(juni);
        }
        require(deform->Destroy(trent) == GR_OK, "destroy Trent");
        update(juni);
        require(deform->Destroy(juni) == GR_OK, "destroy Juni");
    }
    std::puts("twelve paired skeleton creation and teardown rounds passed");

    void* actor = make_character("BODIES/pl_trent_body.dfm", "HEADS/pi_pirate5_head.dfm");
    void* actor_root = G_InvalidEngineHandle;
    require(deform->GetFirstBone(actor, &actor_root) == GR_OK &&
                actor_root != G_InvalidEngineHandle, "actor root");
    void* const actor_archetype = engine->GetInstanceArchetype(actor_root);
    require(actor_archetype != G_InvalidEngineHandle, "actor root archetype");
    engine->ReleaseHandle(actor_archetype);
    void* child = engine->GetRelatedInstance(actor_root, 0, G_InvalidEngineHandle);
    require(child != G_InvalidEngineHandle, "compound actor has a child");
    FEngineName name{"external", 0x1234};
    void* archetype = engine->CreateCompoundArchetype(&name);
    require(archetype != G_InvalidEngineHandle, "synthetic external archetype");
    void* external = engine->CreateInstance(archetype, nullptr);
    engine->ReleaseHandle(archetype);
    require(external && external != G_InvalidEngineHandle, "synthetic external parent");
    FEngineJointWord payload[G_EngineJointPayloadDwords]{};
    const float identity[]{1,0,0,0,1,0,0,0,1};
    std::memcpy(payload+7, identity, sizeof(identity));
    require(engine->DestroyJoint(actor_root, child) == 1, "unlink owned bone from actor");
    require(engine->CreateJoint(external, child, payload) == 1, "attach it to live external parent");
    require(engine->UpdateInstance(external, 0, nullptr) == GR_OK, "compose reattached bone");
    void* original = nullptr;
    require(engine->GetInstanceTransformObject(child, &original) == GR_OK && original,
            "read externally owned bone transform");
    auto* borrowed = static_cast<IInstanceTransform*>(original);
    float world_before[12], local_before[3];
    std::memcpy(world_before, borrowed->GetMatrix(child), sizeof(world_before));
    std::memcpy(local_before, borrowed->GetPosition(child), sizeof(local_before));
    void* descendant = engine->GetRelatedInstance(child, 0, G_InvalidEngineHandle);
    require(deform->Destroy(actor) == GR_OK, "destroy actor holding bone transform");
    require(engine->GetRelatedInstance(external, 0, G_InvalidEngineHandle) == child,
            "bone reparenting preserves external hierarchy ownership");
    void* surviving = nullptr;
    require(engine->GetInstanceTransformObject(child, &surviving) == GR_OK && surviving,
            "read surviving bone transform");
    require(surviving != original, "surviving bone must release the freed holder transform");
    auto* owned = static_cast<IInstanceTransform*>(surviving);
    require(std::memcmp(world_before, owned->GetMatrix(child), sizeof(world_before)) == 0 &&
            std::memcmp(local_before, owned->GetPosition(child), sizeof(local_before)) == 0,
            "transform replacement preserves world and local pose");
    require(engine->GetRelatedInstance(child, 0, G_InvalidEngineHandle) == descendant,
            "transform replacement preserves the surviving bone subtree");
    require(engine->UpdateInstance(external, 0, nullptr) == GR_OK, "recompose surviving parent");
    require(engine->DestroyInstance(external) == GR_OK, "destroy surviving parent");
    std::puts("detached bone ownership passed");

}

static void check_material_texture_property_words(IMaterial* material)
{
    auto const flags = reinterpret_cast<std::uintptr_t>(material->GetParameterAddress(7));
    auto const addressU = reinterpret_cast<std::uintptr_t>(material->GetParameterAddress(8));
    auto const addressV = reinterpret_cast<std::uintptr_t>(material->GetParameterAddress(9));
    require(flags != 0 && addressU == flags + 4 && addressV == addressU + 4,
            "texture flags and address modes are adjacent 32-bit words");

    FShadingPropertyValue u{9, 1, 0, 0, 0};
    FShadingPropertyValue v{9, 2, 0, 0, 0};
    require(material->SetParameterValue(9, &v) == GR_OK &&
                material->SetParameterValue(8, &u) == GR_OK &&
                material->GetParameterValue(8, &u) == GR_OK && u.Payload0 == 1 &&
                material->GetParameterValue(9, &v) == GR_OK && v.Payload0 == 2,
            "setting a texture address mode preserves its neighbor");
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
        if (iteration == 0) {
            check_archetype_crc_width(engine);
            check_hardpoint_crc_width(engine, static_cast<IHardpoint*>(held[0]));
            check_renderer_result_width(engine, static_cast<IRenderer2*>(held[2]),
                                        static_cast<IFLAppearance*>(held[3]));
            IMaterialLibrary* library = nullptr;
            require(system->QueryInterface(Iids::MaterialLibrary,
                        reinterpret_cast<void**>(&library)) == GR_OK && library,
                    "material library");
            check_material_group_width(manager, library);
            IMaterial* singlePass = nullptr;
            require(library->FindOrCreate("material_result_test", "DcDt", nullptr, &singlePass) ==
                        GR_OK && singlePass, "create single-pass material");
            check_material_result_width(singlePass);
            check_material_texture_property_words(singlePass);
            singlePass->Release();
            IMaterial* hudIcon = nullptr;
            require(library->FindOrCreate("hud_icon_amd64_test", "HUDIconMaterial", nullptr,
                                         &hudIcon) == GR_OK && hudIcon,
                    "create HUDIconMaterial through the material library");
            check_material_texture_property_words(hudIcon);
            hudIcon->Release();
            IMaterial* eye = nullptr;
            require(library->FindOrCreate("eye_amd64_test", "EyeMaterial", nullptr, &eye) ==
                        GR_OK && eye, "create EyeMaterial through the material library");
            check_material_result_width(eye);
            check_material_texture_property_words(eye);
            FShadingPropertyRecord descriptor{};
            require(eye->GetParameterDescriptor(6, &descriptor) == GR_OK &&
                        std::strcmp(descriptor.Name, "Dt_name") == 0 &&
                        descriptor.Current.Type == 7, "shared EyeMaterial texture descriptor");
            descriptor.Current.ReleaseOwnedPayload();
            descriptor.Default.ReleaseOwnedPayload();
            descriptor.Saved.ReleaseOwnedPayload();
            FShadingPropertyValue texture{};
            texture.Assign(7, "eye_test_texture");
            require(eye->SetParameterValue(6, &texture) == GR_OK &&
                        eye->GetParameterValue(6, &texture) == GR_OK &&
                        std::strcmp(reinterpret_cast<const char*>(texture.Payload0),
                                    "eye_test_texture") == 0, "round trip EyeMaterial texture");
            texture.ReleaseOwnedPayload();
            eye->Release();
            library->Release();
            check_part_load_recovery(static_cast<IDeformable*>(held[1]));
            check_character_transform_lifetime(engine, static_cast<IDeformable*>(held[1]));
        }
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
