#include "server_iserverimpl.h"
#include "server_cobject.h"
#include "server_basedb.h"
#include "content.h"
#include "common_server.h"
#include "DALib.h"
#include "Cargo.h"
#include "FactionProps.h"
#include "RandomMissionGen.h"
#include "RandomEncounters.h"
#include "RefHandle.h"
#include "Encounters.h"
#include "common_ini.h"
#include "common_cequip.h"
#include "common_misc.h"
#include "dacom.h"
#include "linux_port/module_loader.h"

#include <cstdio>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <vector>
#include <string>
#include <unistd.h>

extern char GDllPath[260];

static int Checks, Failures;
#define CHECK(expr) do { ++Checks; if (!(expr)) { \
    std::fprintf(stderr,"line %d: %s\n",__LINE__,#expr); ++Failures; } } while (0)

static void check_saved_encounter_formations(const fl_port::ModuleHandle& content)
{
    using CreateParams = bool (*)(const char*, FRandEncParams**);
    using CreatePopulator = bool (*)(const char*, FRandEncPopulator**);
    auto createParams = reinterpret_cast<CreateParams>(
        fl_port::get_module_symbol(content, "_Z19CreateRandEncParamsPKcPP14FRandEncParams"));
    auto createPopulator = reinterpret_cast<CreatePopulator>(
        fl_port::get_module_symbol(content, "_Z22CreateRandEncPopulatorPKcPP17FRandEncPopulator"));
    auto* formations = static_cast<std::map<unsigned int, FFormation>*>(
        fl_port::get_module_symbol(content, "GFormations"));
    auto* classes = static_cast<std::map<unsigned int, std::vector<unsigned int>>*>(
        fl_port::get_module_symbol(content, "GRmShipClasses"));
    CHECK(createParams && createPopulator && formations && classes);
    if (!createParams || !createPopulator || !formations || !classes)
        return;

    const auto formationId = CreateID("native_probe_formation");
    const auto classId = CreateID("native_probe_class");
    const auto [formation, insertedFormation] = formations->try_emplace(formationId);
    const auto [shipClass, insertedClass] = classes->try_emplace(classId, std::vector<unsigned int>{42});
    CHECK(insertedFormation && insertedClass);
    constexpr char definition[] = "[MsnRandEnc]\n"
                                  "formation = native_probe_formation, 1.5, 2, 4, native_probe_class, 0.75\n";
    for (bool lane : {true, false}) {
        const char* paramsName = lane ? "TLParams" : "SPParams";
        TRefHandle<FRandEncParams> original, restored;
        TRefHandle<FRandEncPopulator> populator;
        if (!createParams(paramsName, &original.Pointer) || !createParams(paramsName, &restored.Pointer) ||
            !createPopulator(lane ? "TLPzr" : "SPPzr", &populator.Pointer)) {
            CHECK(false);
            continue;
        }
        auto parse = [&](const char* data, std::size_t size, FRandEncParams* params) {
            INI_Reader reader;
            if (!reader.open_memory(data, size) || !reader.read_header()) {
                CHECK(false);
                return;
            }
            populator->Parse(&reader, params);
            CHECK(params->Formations.size() == 1);
            if (params->Formations.empty()) return;
            const auto& row = params->Formations.front();
            CHECK(row.Nickname.Id == formationId && row.Formation == &formation->second);
            CHECK(row.Weight == 1.5f && row.MinCount == 2 && row.MaxCount == 4);
            CHECK(row.ShipChoices.size() == 1 && row.ShipChoices.front().ShipClasses == shipClass->second &&
                  row.ShipChoices.front().Weight == 0.75f);
        };
        parse(definition, sizeof(definition) - 1, original);
        std::unique_ptr<FILE, decltype(&std::fclose)> file(std::tmpfile(), std::fclose);
        CHECK(file);
        if (!file) continue;
        std::fputs("[RandomEncounter]\n", file.get());
        original->Dump(file.get());
        std::rewind(file.get());
        char saved[4096];
        const auto size = std::fread(saved, 1, sizeof(saved), file.get());
        CHECK(size > 0 && size < sizeof(saved) && std::feof(file.get()));
        parse(saved, size, restored);
    }
    if (insertedFormation) formations->erase(formation);
    if (insertedClass) classes->erase(shipClass);
}

static void check_external_equipment_connector()
{
    class ExternalEquipProbe final : public CExternalEquip
    {
    public:
        explicit ExternalEquipProbe(long Connector)
            : CExternalEquip(0, nullptr, 0, nullptr, false), Connector(Connector) {}

        long GetParentConnector(bool Search) const override
        {
            return Search ? Connector : CExternalEquip::GetParentConnector(false);
        }

        using CExternalEquip::Connect;
        using CExternalEquip::Disconnect;

    private:
        long Connector;
    };

    const auto instance = sizeof(long) > 4 ? 0x12348000abc0ULL : 0x7abc1234ULL;
    ExternalEquipProbe equipment(static_cast<long>(instance));
    CHECK(equipment.Connect("HpTest"));
    CHECK(equipment.GetParentConnector(false) == static_cast<long>(instance));
    CHECK(equipment.IsConnected());
    ExternalEquipProbe copy(equipment);
    CHECK(copy.GetParentConnector(false) == static_cast<long>(instance));
    equipment.Disconnect();
    CHECK(equipment.GetParentConnector(false) == -1);
    CHECK(!equipment.IsConnected());
}

static void check_gun_joint_limits(ICOManager* manager)
{
    AGGDESC desc{sizeof(AGGDESC), "Engine"};
    IEngine* engine = nullptr;
    CHECK(manager->CreateInstance(&desc, reinterpret_cast<void**>(&engine)) == GR_OK && engine);
    if (!engine)
        return;

    FEngineName name{"native_gun_joint", 0x896edac4u};
    void* archetype = engine->CreateCompoundArchetype(&name);
    CHECK(archetype != G_InvalidEngineHandle);
    void* root = engine->CreateInstance(archetype, nullptr);
    void* pitch = engine->CreateInstance(archetype, nullptr);
    CHECK(root != G_InvalidEngineHandle && pitch != G_InvalidEngineHandle);
    FEngineJointWord joint[G_EngineJointPayloadDwords] = {2};
    const float identity[]{1, 0, 0, 0, 1, 0, 0, 0, 1};
    const float axis_and_limits[]{1, 0, 0, -0.2f, 0.4f};
    std::memcpy(joint + 7, identity, sizeof(identity));
    std::memcpy(joint + 16, axis_and_limits, sizeof(axis_and_limits));
    CHECK(engine->CreateJoint(root, pitch, joint) == 1);
    float root_transform[]{1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0};
    CHECK(engine->SetInstanceMatrix(root, root_transform) == GR_OK);
    CHECK(engine->UpdateInstance(root, 0, nullptr) == GR_OK);

    class GunProbe final : public CEGun
    {
    public:
        GunProbe(CEqObj* owner, const Archetype::Gun* arch, Archetype::Munition& munition,
                 void* connector, void* root, void* pitch)
            : CEGun(owner, 0, arch, false), Connector(reinterpret_cast<long>(connector)),
              Root(reinterpret_cast<long>(root))
        {
            Projectile = &munition;
            Projectile->AddRef();
            if (connector == root)
                Pitch.Bind(this, reinterpret_cast<long>(pitch));
            else
                LocateJoints();
            Barrels[0].EngineIndex = reinterpret_cast<long>(pitch);
            Barrels[0].Orient = Matrix(1, 0, 0, 0, 1, 0, 0, 0, 1);
        }

        bool IsConnected() const override { return true; }
        long GetParentConnector(bool) const override { return Connector; }
        long GetRootIndex() const override { return Root; }

    private:
        long Connector;
        long Root;
    };
    DALib::Engine = engine;
    {
        CSolar owner;
        Archetype::Gun gun_arch;
        gun_arch.PowerUsage = 0;
        gun_arch.RefireDelay = 0;
        Archetype::Munition munition;
        GunProbe gun(&owner, &gun_arch, munition, root, root, pitch);
        CHECK(gun.CanPointAt(Vector{0, 3, -10}, 0.01f));
        CHECK(gun.CanPointAt(Vector{0, -1, -10}, 0.01f));
        CHECK(!gun.CanPointAt(Vector{0, 5, -10}, 0.01f));
        CHECK(!gun.CanPointAt(Vector{0, -3, -10}, 0.01f));

        const float old_cone = MUZZLE_CONE_ANGLE;
        MUZZLE_CONE_ANGLE = 2.0f;
        for (float angle : {-0.1f, 0.1f}) {
            gun.Pitch.Desired = angle;
            gun.Pitch.Tick(1.0f);
            CHECK(std::abs(gun.Pitch.Current - angle) < 0.0001f);
            CHECK(engine->UpdateInstance(root, 0, nullptr) == GR_OK);
            const Vector target{0, std::sin(angle), -std::cos(angle)};
            CHECK(gun.Fire(target) == FireOk);
            CHECK(gun.Fire(Vector{0, -target.y, target.z}) == FireMuzzleCone);
        }
        MUZZLE_CONE_ANGLE = old_cone;
    }
    // Exercise both side-mounted frames through the same joint discovery and
    // animation update the client calls after applying a target point.
    for (float roll_sign : {1.0f, -1.0f}) {
        CSolar owner;
        void* connector = engine->CreateInstance(archetype, nullptr);
        void* yaw = engine->CreateInstance(archetype, nullptr);
        void* barrel = engine->CreateInstance(archetype, nullptr);
        CHECK(engine->SetInstanceUserData(connector, &owner) == GR_OK);
        CHECK(engine->SetInstanceUserData(yaw, &owner) == GR_OK);
        CHECK(engine->SetInstanceUserData(barrel, &owner) == GR_OK);
        owner.EngineInstanceId = reinterpret_cast<long>(connector);

        const float mount_orientation[]{0, -roll_sign, 0, roll_sign, 0, 0, 0, 0, 1};
        const float mount_axis_and_limits[]{-roll_sign, 0, 0, -0.7853982f, 0.7853982f};
        FEngineJointWord mount_joint[G_EngineJointPayloadDwords] = {2};
        std::memcpy(mount_joint + 7, mount_orientation, sizeof(mount_orientation));
        std::memcpy(mount_joint + 16, mount_axis_and_limits, sizeof(mount_axis_and_limits));
        CHECK(engine->CreateJoint(connector, yaw, mount_joint) == 1);
        const float barrel_axis_and_limits[]{1, 0, 0, 0, 0.7853982f};
        std::memcpy(joint + 16, barrel_axis_and_limits, sizeof(barrel_axis_and_limits));
        CHECK(engine->CreateJoint(yaw, barrel, joint) == 1);

        const Matrix pose = EulerMatrix(Vector{30, -50, 15});
        float transform[12];
        std::memcpy(transform, pose.E, sizeof(pose.E));
        transform[9] = 123.25f;
        transform[10] = -17.5f;
        transform[11] = 69.0f;
        CHECK(engine->SetInstanceMatrix(connector, transform) == GR_OK);
        CHECK(engine->UpdateInstance(connector, 0, nullptr) == GR_OK);
        {
            Archetype::Gun gun_arch;
            gun_arch.PowerUsage = 0;
            gun_arch.RefireDelay = 0;
            gun_arch.TurnRate = 4.0f;
            Archetype::Munition munition;
            GunProbe gun(&owner, &gun_arch, munition, connector, yaw, barrel);
            const float old_cone = MUZZLE_CONE_ANGLE;
            MUZZLE_CONE_ANGLE = 2.0f;
            for (float vertical : {3.0f, -3.0f}) {
                Csys frame;
                frame.init(gun.GetTurretOrigin(), pose);
                const Vector target = frame.trans_from_frame(Vector{-roll_sign, vertical, -10.0f});
                gun.SetTargetPoint(target);
                CHECK(gun.Update(0.25f, 0));
                AnimDB::Update(0.25f);
                CHECK(gun.Fire(target) == FireOk);
            }
            MUZZLE_CONE_ANGLE = old_cone;
        }
        owner.EngineInstanceId = -1;
        engine->DestroyInstance(connector);
    }
    engine->ReleaseHandle(archetype);
    DALib::Engine = nullptr;
    engine->DestroyInstance(root);
    engine->Release();
}

static void check_base_records()
{
    using namespace pub::GF;
    constexpr unsigned room_id = 0x58270ba1;
    constexpr unsigned base_id = 0xff4fc5a2;
    constexpr std::uint32_t guard = 0x12340678;
    BaseDB* const database = GetBaseDB();
    RoomData room_data;
    room_data.CharacterPlacements.push_back(new CharPlaceInfo());
    room_data.CharacterPlacements.front()->Posture = -1;
    FRoomEntry room;
    room.RoomId = room_id;
    room.Data = &room_data;
    FBaseEntry base;
    base.BaseId = base_id;

    const AmbientScriptDescription description{room_id, 1, 0, "fixture.thn", 0};
    struct
    {
        RecordHandle Handle;
        std::uint32_t Guard;
    } record{AmbientScriptCreate(description), guard};
    CHECK(record.Handle == InvalidRecordHandle);
    AmbientScriptDestroy(&record.Handle);
    CHECK(record.Handle == InvalidRecordHandle && record.Guard == guard);

    database->LocationMap.emplace(room_id, &room);
    database->BaseMap.emplace(base_id, &base);
    auto check_removal = [&](const auto& records, RecordHandle handle, auto destroy) {
        record.Handle = handle;
        CHECK(handle != InvalidRecordHandle && records.count(handle) == 1);
        destroy(&record.Handle);
        CHECK(record.Handle == InvalidRecordHandle && record.Guard == guard);
        CHECK(records.count(handle) == 0);
    };
    check_removal(database->AmbientScriptMap, AmbientScriptCreate(description), AmbientScriptDestroy);
    CharacterBehaviorDescription behavior;
    behavior.Field00 = room_id;
    check_removal(database->BehaviorMap, CharacterBehaviorCreate(behavior), CharacterBehaviorDestroy);
    NewsBroadcastDescription news{};
    news.BaseId = base_id;
    news.LogoTexture = "";
    news.AudioName = "";
    check_removal(database->NewsMap, NewsBroadcastCreate(news), NewsBroadcastDestroy);
    MissionVendorOfferDescription offer{};
    offer.BaseId = base_id;
    check_removal(database->MissionVendorMap, MissionVendorOfferCreate(offer), MissionVendorOfferDestroy);

    PlacementPosture posture[]{0, guard};
    CHECK(GetCharacterPlacementPosture(room_id, 0, posture[0]) == 0);
    CHECK(posture[0] == UINT32_MAX && posture[1] == guard);

    database->BaseMap.erase(base_id);
    database->LocationMap.erase(room_id);
}

static void check_zone_property_flags(const std::filesystem::path& data)
{
    using Universe::ZonePropertyFlags;
    static_assert(sizeof(ZonePropertyFlags) == 4);
    constexpr ZonePropertyFlags inner_flags = 0x80000040u;
    constexpr ZonePropertyFlags outer_flags = 0x00200000u;
    const auto zone_id = CreateID("native_inner_zone");
    const auto system_id = CreateID("native_zone_system");
    {
        std::ofstream universe(data / "native_universe.ini");
        universe << "[System]\nnickname = native_zone_system\nmsg_id_prefix = nt\n"
                    "file = native_system.ini\n";
        std::ofstream system(data / "native_system.ini");
        system << "[Zone]\nnickname = native_inner_zone\npos = 0, 0, 0\n"
                  "shape = SPHERE\nsize = 100\nproperty_flags = -2147483584\n"
                  "[Zone]\nnickname = native_outer_zone\npos = 0, 0, 0\n"
                  "shape = SPHERE\nsize = 200\nproperty_flags = 2097152\n";
    }
    CHECK(Universe::Startup("native_universe.ini"));

    ZonePropertyFlags props[2] = {0, 0x12345678u};
    CHECK(pub::Zone::GetProperties(zone_id, props[0]) == 0);
    CHECK(props[0] == inner_flags && props[1] == 0x12345678u);
    CHECK(pub::Zone::GetProperties(0, props[0]) == -2);
    CHECK(props[0] == inner_flags);

    CHECK(pub::System::GetNestedProperties(system_id, Vector{0, 0, 0}, props[0]) == 0);
    CHECK(props[0] == (inner_flags | outer_flags) && props[1] == 0x12345678u);
    CHECK(pub::System::GetNestedProperties(system_id, Vector{150, 0, 0}, props[0]) == 0);
    CHECK(props[0] == outer_flags && props[1] == 0x12345678u);
    Universe::Shutdown();
}

int main(int argc, char** argv)
{
    if (argc != 2) return 1;
    IServer* server = GetServerInterface();
    CHECK(server && server == static_cast<IServer*>(&Server));
    CHECK(GetChatServerInterface() == static_cast<IChatServer*>(&Server));
    CHECK(static_cast<void*>(server) != GetChatServerInterface());
    CHECK(dynamic_cast<IChatServer*>(server) == static_cast<IChatServer*>(&Server));
    ServerStats stats;
    std::memset(&stats,0xff,sizeof(stats));
    Server.GetServerStats(stats);
    CHECK(stats.PlayerCount == 0);
    CHECK(stats.Reserved1 == 0 && stats.Reserved2 == 0 && stats.Reserved3 == 0);

    // Content's static generator reads configuration during dlopen, just as
    // Windows loads it after DALib has opened its actual DATA filesystem.
    const std::filesystem::path directory(argv[1]);
    auto dacom = fl_port::load_module(directory/"libdacom.so");
    CHECK(dacom);
    if (!dacom) return 1;
    auto* manager = DACOM_Acquire();
    CHECK(manager);
    const std::string config = "[DACOM]\nIgnoreDACOMEnv=true\nDllPath=" + directory.string() +
        "\n[Libraries]\nReadFile.dll\nx86math.dll\nEngBase.dll\nsystem.dll\n";
    CHECK(manager->SetINIConfig(config.c_str(),2) >= 0);
    check_external_equipment_connector();
    check_gun_joint_limits(manager);
    check_base_records();
    const Transform base{Matrix(1, 0, 0, 0, 1, 0, 0, 0, 1), Vector{10, -20, 30}};
    constexpr float radius = 100.0f;
    std::srand(17);
    for (unsigned draw = 0; draw < 12; ++draw) {
        Vector result{};
        CHECK(pub::SpaceObj::GetEmptyPos(0, base, radius, 0.0f,
                                        pub::SpaceObj::POS_SEL_3D_VOLUME, result) == 0);
        CHECK(result.x >= 10 && result.x <= 110 &&
              result.y >= -20 && result.y <= 80 &&
              result.z >= 30 && result.z <= 130);
    }

    DALib::Dacom = manager;
    char temporary[] = "/tmp/fl-content-data-XXXXXX";
    CHECK(mkdtemp(temporary));
    const auto missions = std::filesystem::path(temporary)/"rAnDoMmIsSiOnS";
    std::filesystem::create_directories(missions);
    { std::ofstream file(missions/"NPCRANKTODIFF.INI");
      file << "[RankAndFormationSizeToDifficulty]\nNPCRank = 3, 1.25, 2.5\n"; }
    { std::ofstream file(missions/"DIFF2MONEY.INI");
      file << "[Diff2Money]\nDiff2Money = 1.0, 100\nDiff2Money = 3.0, 500\n"; }
    { std::ofstream file(missions/"VIGNETTEPARAMS.INI");
      file << "[DataNode]\nnode_id = 1\nobjective_text = custom_objective, 101\n"
              "objective_text = destroy_loot, 102\n"; }
    DALib::OpenData(temporary);
    CHECK(DALib::Data);
    if (!DALib::Data) return 1;
    check_zone_property_flags(temporary);
    // Exercise the real mission loader, not only the lower-level ELF loader.
    // Absolute ELF and retail DLL aliases must ignore the configured prefix;
    // relative mission names must keep using it, independent of cwd.
    const auto previous_cwd = std::filesystem::current_path();
    std::filesystem::current_path(temporary);
    char previous_dll_path[sizeof(GDllPath)];
    std::memcpy(previous_dll_path, GDllPath, sizeof(GDllPath));
    const std::string mission_directory = std::filesystem::absolute(directory).string();
    CHECK(mission_directory.size() < sizeof(GDllPath));
    std::snprintf(GDllPath, sizeof(GDllPath), "%s", mission_directory.c_str());
    const std::string paths[] = {
        (directory / "libContent.so").string(),
        (directory / "Content.dll").string(),
        "Content.dll"
    };
    for (const auto& path : paths) {
        HMODULE module = pub::DLL_LoadLibrary(path.c_str());
        CHECK(module != nullptr);
        if (module) {
            CHECK(GetProcAddress(module, "CreateInstance") != nullptr);
            CHECK(GetProcAddress(module, "DestroyInstance") != nullptr);
            CHECK(FreeLibrary(module));
        }
    }
    std::memcpy(GDllPath, previous_dll_path, sizeof(GDllPath));
    std::filesystem::current_path(previous_cwd);
    auto content = fl_port::load_module(directory/"libContent.so");
    CHECK(content);
    if (content) {
        check_saved_encounter_formations(*content);
        using Create = IDLL* (__cdecl*)(unsigned int, const char*, const void*);
        using Destroy = void (__cdecl*)(IDLL*);
        auto create = reinterpret_cast<Create>(fl_port::get_module_symbol(*content,"CreateInstance"));
        auto destroy = reinterpret_cast<Destroy>(fl_port::get_module_symbol(*content,"DestroyInstance"));
        CHECK(create && destroy);
        const auto* ranks = static_cast<const std::map<int,std::vector<float>>*>(
            fl_port::get_module_symbol(*content,"GRmNpcRankToDifficulty"));
        const auto* money = static_cast<const std::map<float,int>*>(
            fl_port::get_module_symbol(*content,"GRmDiff2Money"));
        CHECK(ranks && ranks->count(3) == 1 && ranks->at(3) == std::vector<float>({1.25f,2.5f}));
        CHECK(money && money->size() == 2 && money->at(1.f) == 100 && money->at(3.f) == 500);
        const auto generator = static_cast<FRandomMissionGenerator* const*>(
            fl_port::get_module_symbol(*content, "GRandomMissionGenerator"));
        CHECK(generator && *generator && (*generator)->Nodes.count(1) == 1);
        if (generator && *generator && (*generator)->Nodes.count(1) == 1) {
            const auto& objectives = (*generator)->Nodes.at(1).Params.ObjectiveText.Texts;
            CHECK(objectives.size() == 1 && objectives.count(10) == 1 &&
                  objectives.at(10).StrId == 102);
        }
        using LoadFaction = void (*)(INI_Reader*);
        using PickVoice = bool (*)(const FFactionProps*, unsigned int, unsigned int*);
        auto loadFaction = reinterpret_cast<LoadFaction>(
            fl_port::get_module_symbol(*content, "_Z16LoadFactionPropsP10INI_Reader"));
        auto pickVoice = reinterpret_cast<PickVoice>(
            fl_port::get_module_symbol(*content, "_ZNK13FFactionProps9PickVoiceEjPj"));
        auto* factions = static_cast<FFactionPropsMap*>(
            fl_port::get_module_symbol(*content, "GFactionProps"));
        auto* voices = static_cast<std::vector<FVoiceProperties>*>(
            fl_port::get_module_symbol(*content, "GVoiceProperties"));
        CHECK(loadFaction && pickVoice && factions && voices);
        if (loadFaction && pickVoice && factions && voices) {
            constexpr char fixture[] = "[FactionProps]\nscan_announce = false\n";
            INI_Reader reader;
            CHECK(reader.open_memory(fixture, sizeof(fixture) - 1));
            loadFaction(&reader);
            const auto group = factions->find(0);
            CHECK(group != factions->end());
            if (group != factions->end()) {
                group->second.Voices = {91, 92};
                voices->push_back({91, 1, {}});
                voices->push_back({92, 2, {}});
                for (unsigned int seed = 0; seed < 8; ++seed) {
                    std::srand(seed);
                    unsigned int voice = 0;
                    CHECK(pickVoice(&group->second, 1, &voice) && voice == 91);
                    CHECK(pickVoice(&group->second, 2, &voice) && voice == 92);
                    CHECK(!pickVoice(&group->second, 4, &voice));
                }
            }
        }
        using RollName = bool (*)(const FmtStr*, const FmtStr*, int*);
        auto rollName = reinterpret_cast<RollName>(
            fl_port::get_module_symbol(*content, "_Z16RollNpcNameValuePK6FmtStrS1_Pi"));
        CHECK(rollName != nullptr);
        if (rollName) {
            std::srand(1);
            int mixedModuleName = 0;
            rollName(nullptr, nullptr, &mixedModuleName);
            CHECK(mixedModuleName == 1);
            const Vector mixedModuleBox = random_inside_box(1.f, 1.f, 1.f);
            CHECK(mixedModuleBox.x == 18467.f / 32768.f);
            CHECK(mixedModuleBox.y == 6334.f / 32768.f);
            CHECK(mixedModuleBox.z == 26500.f / 32768.f);
            constexpr unsigned seed = 17;
            std::srand(seed);
            (void)std::rand();
            const int next = std::rand();
            std::srand(seed);
            int first = 0;
            rollName(nullptr, nullptr, &first);
            CHECK(first >= 1 && first <= 5);
            CHECK(std::rand() == next);
            std::srand(seed);
            int replay = 0;
            rollName(nullptr, nullptr, &replay);
            CHECK(replay == first);
        }
        using PickCargo = const FCargoPick* (*)(const std::vector<FCargoPick>*);
        auto pickCargo = reinterpret_cast<PickCargo>(
            fl_port::get_module_symbol(*content, "_Z17PickWeightedCargoPKSt6vectorI10FCargoPickSaIS0_EE"));
        CHECK(pickCargo != nullptr);
        if (pickCargo) {
            const std::vector<FCargoPick> cargo{{100, 1, 1.0f}, {101, 1, 1.0f}};
            std::srand(17);
            unsigned firstPicks = 0;
            for (unsigned draw = 0; draw < 128; ++draw) {
                const auto* pick = pickCargo(&cargo);
                CHECK(pick == &cargo[0] || pick == &cargo[1]);
                firstPicks += pick == &cargo[0];
            }
            CHECK(firstPicks > 32 && firstPicks < 96);
        }
        if (create && destroy) {
            CHECK(create(1,"native-missing-controller",nullptr) == nullptr);
            destroy(nullptr);
        }
        fl_port::unload_module(*content);
    }
    DALib::CloseData();
    DALib::Dacom = nullptr;
    CHECK(manager->Shutdown() >= 0);
    fl_port::unload_module(*dacom);
    std::filesystem::remove_all(temporary);
    std::printf("checks=%d failures=%d\n",Checks,Failures);
    return Failures ? 1 : 0;
}
