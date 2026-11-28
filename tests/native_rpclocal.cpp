#include "rpc_payloads.h"
#include "portable_utf16.h"
#include "common_goods.h"
#include "common_iface.h"
#include "common_misc.h"
#include "common_server.h"
#include "linux_port/module_loader.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <typeinfo>

static unsigned checks;
static void require(bool condition, const char* message)
{
    ++checks;
    if (!condition) { std::fprintf(stderr, "%s\n", message); std::abort(); }
}
int main(int argc, char** argv)
{
    require(argc == 2, "module directory");
    // Both concrete classes used the same PE name. Keep the real implementations
    // distinct in the ELF process, even when both module factories are exported.
    const std::filesystem::path directory(argv[1]);
    auto proxyModule = fl_port::load_module(directory/"librpclocal.so");
    auto serverModule = fl_port::load_module(directory/"libServer.so");
    require(proxyModule && serverModule, "actual modules load");
    using Getter = IServer* (*)();
    auto proxyGetter = reinterpret_cast<Getter>(fl_port::get_module_symbol(*proxyModule,"GetServerInterface"));
    auto serverGetter = reinterpret_cast<Getter>(fl_port::get_module_symbol(*serverModule,"GetServerInterface"));
    require(proxyGetter && serverGetter, "both real factory symbols");
    auto* proxy = proxyGetter(); auto* server = serverGetter();
    require(proxy && server && proxy != server, "distinct real Server objects");
    require(std::strcmp(typeid(*proxy).name(),typeid(*server).name()) != 0,
            "distinct native proxy/server concrete types");
    require(dynamic_cast<IChatServer*>(proxy) && dynamic_cast<IChatServer*>(server), "real chat facets");

    FPacketSerializer serializer;
    require(RpcRegisterChannel1Types(&serializer) == 0, "common packet registry");
    require(RpcRegisterChannel2Types(&serializer) == 0, "server packet registry");
    require(RpcRegisterChannel3Types(&serializer) == 0, "actual packet registry");

    const auto checkWirePacket = [&serializer](unsigned channel, unsigned opcode,
                                                const unsigned char* expected, unsigned size) {
        FPacketBase* packet = nullptr;
        require(serializer.Allocate(channel, opcode, &packet) == 0 && packet, "create wire packet");
        unsigned decoded = 0;
        require(packet->Decode(expected + 2, size - 2, &decoded) == 0 && decoded == size - 2,
                "decode wire packet");
        unsigned char storage[64]{};
        auto* output = storage;
        unsigned encoded = 0;
        require(packet->Encode(&output, sizeof(storage), &encoded) == 0 &&
                encoded == size && std::memcmp(storage, expected, size) == 0,
                "re-encode wire packet with unchanged wire bytes");
        packet->Release();
    };
    const unsigned char munitionCollision[]{
        3, 3, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88,
        0x99, 0xaa, 0xbb, 0xcc, 0xdd, 0xee,
        0x00, 0x00, 0x00, 0x80, 0x12, 0x34, 0x80, 0x7f, 0x00, 0x00, 0x80, 0x3f
    };
    checkWirePacket(3, 3, munitionCollision, sizeof(munitionCollision));
    {
        FPacketBase* packet = nullptr;
        require(serializer.Allocate(1, 1, &packet) == 0 && packet, "allocate quantization stream");
        unsigned char bytes[3]{};
        FRpcMarshalStream stream(*packet, bytes, sizeof(bytes));
        require(stream.PutQuantized(16777218.0f, 255.0) &&
                stream.PutQuantizedWord(-16777218.0f, 255.0) &&
                bytes[0] == 0xfe && bytes[1] == 0x02 && bytes[2] == 0xfe,
                "quantization keeps the low bits of a value beyond signed 32-bit range");
        packet->Release();
    }
    const auto checkFireWeapon = [&](bool multiplayer, float targetY,
                                     const unsigned char* expected, unsigned size) {
        SetMultiPlayer(multiplayer);
        XFireWeaponInfo fire;
        fire.ObjectId = 0x12345678;
        fire.TargetPos = {32.0f, targetY, -32.0f};
        fire.Hardpoints.push_back(0x4321);
        const FRpcArg args[] = {1, reinterpret_cast<FRpcArg>(&fire)};
        FPacketBase* packet = nullptr;
        require(serializer.Allocate(1, 2, &packet) == 0 && packet, "create fire packet");
        const auto* codec = RpcFindPayloadCodec(1, 2);
        require(codec && codec->Marshal(packet, args, 2), "marshal native fire request");
        unsigned char storage[32]{};
        auto* output = storage;
        unsigned encoded = 0;
        require(packet->Encode(&output, sizeof(storage), &encoded) == 0 &&
                encoded == size && std::memcmp(storage, expected, size) == 0,
                "fire request keeps the signed coordinate bytes");
        packet->Release();

        require(serializer.Allocate(1, 2, &packet) == 0 && packet, "create incoming fire packet");
        unsigned decoded = 0;
        require(packet->Decode(expected + 2, size - 2, &decoded) == 0 && decoded == size - 2,
                "decode fire request");
        const auto* firePayload = reinterpret_cast<const FPayloadCommonFireWeapon*>(packet->Payload());
        const float decodedY = firePayload->TargetPos.y;
        require((multiplayer ? std::abs(decodedY - targetY) < 0.25f : decodedY == targetY) &&
                firePayload->Hardpoints.Count() == 1 && firePayload->Hardpoints.Begin[0] == 0x4321,
                "decoded fire request retains the aim direction and hardpoint");
        packet->Release();
    };
    const bool originalSinglePlayer = SinglePlayer();
    const unsigned char fireSpUp[]{2, 1, 0x78, 0x56, 0x34, 0x12, 0, 0, 0, 0x42,
                                  0, 0, 0, 0x45, 0, 0, 0, 0xc2, 1, 0x21, 0x43};
    const unsigned char fireSpDown[]{2, 1, 0x78, 0x56, 0x34, 0x12, 0, 0, 0, 0x42,
                                    0, 0, 0, 0xc5, 0, 0, 0, 0xc2, 1, 0x21, 0x43};
    checkFireWeapon(false, 2048.0f, fireSpUp, sizeof(fireSpUp));
    checkFireWeapon(false, -2048.0f, fireSpDown, sizeof(fireSpDown));
    const unsigned char fireMpUp[]{2, 1, 0x78, 0x56, 0x34, 0x12, 0x59, 0x3f,
                                  0xff, 0x1f, 0xc1, 0x21, 0x43};
    const unsigned char fireMpDown[]{2, 1, 0x78, 0x56, 0x34, 0x12, 0x59, 0x3f,
                                    0x01, 0xe0, 0xc1, 0x21, 0x43};
    checkFireWeapon(true, 2048.0f, fireMpUp, sizeof(fireMpUp));
    checkFireWeapon(true, -2048.0f, fireMpDown, sizeof(fireMpDown));
    SetMultiPlayer(!originalSinglePlayer);

    constexpr int signedRecordKey = -0x76543211;
    constexpr unsigned wireRecordKey = 0x89abcdef;
    MissionVendorProperties offer;
    MissionVendorAcceptance acceptance;
    NewsBroadcastProperties news;
    ScriptBehavior behavior;
    offer.Key = acceptance.Key = news.Key = behavior.BehaviorId = signedRecordKey;
    require(offer.get_key() == wireRecordKey && acceptance.get_key() == wireRecordKey &&
            news.get_key() == wireRecordKey && behavior.get_key() == wireRecordKey,
            "base record accessors preserve all 32 bits of the wire key");

    const unsigned char ambientUpdate[] = {
        0x1f, 2, 0x14, 0, 0, 0, 0xef, 0xcd, 0xab, 0x89, 0x78, 0x56, 0x34, 0x12,
        1, 0, 0, 0, 0, 3, 0, 0, 0, 'b', 'a', 'r'
    };
    const AmbientScriptDescription ambientDesc{0x12345678, 1, 0, "bar", 0};
    AmbientScriptProperties ambient;
    ambient.init(ambientDesc);
    ambient.Key = signedRecordKey;
    unsigned char ambientWire[sizeof(ambientUpdate) - 6]{};
    MarshalBuffer ambientBuffer;
    ambientBuffer.use_write_buffer(ambientWire, sizeof(ambientWire));
    ambient.marshal(&ambientBuffer);
    require(ambientBuffer.get_num_written() == sizeof(ambientWire) &&
            std::memcmp(ambientWire, ambientUpdate + 6, sizeof(ambientWire)) == 0,
            "ambient update contains the expected property bytes");
    checkWirePacket(2, 0x1f, ambientUpdate, sizeof(ambientUpdate));
    AmbientScriptProperties receivedAmbient;
    ambientBuffer.use_read_buffer(ambientWire, sizeof(ambientWire));
    receivedAmbient.unmarshal(&ambientBuffer);
    require(receivedAmbient.get_key() == wireRecordKey, "ambient record matches its wire key");
    const unsigned char destroyAmbient[] = {0x19, 2, 0x78, 0x56, 0x34, 0x12, 0xef, 0xcd, 0xab, 0x89};
    checkWirePacket(2, 0x19, destroyAmbient, sizeof(destroyAmbient));

    const unsigned char equipmentBytes[] = {
        0x24, 2, 1, 0, 2, 0, 0, 0, 0, 0, 0x20, 0x3f, 0x34, 0x12, 0, 0,
        0x78, 0x56, 1, 0, 3, 0, 'H', 'p', 0
    };
    checkWirePacket(2, 0x24, equipmentBytes, sizeof(equipmentBytes));
    const unsigned char emptyEquipmentBytes[] = {0x24, 2, 0, 0};
    checkWirePacket(2, 0x24, emptyEquipmentBytes, sizeof(emptyEquipmentBytes));
    const unsigned char cargoUpdate[] = {
        0x3d, 2, 0xef, 0xcd, 0xab, 0x89, 1, 1, 0, 2, 0, 0, 0, 0, 0, 0x20, 0x3f,
        0x34, 0x12, 0, 0, 0x78, 0x56, 1, 0, 3, 0, 'H', 'p', 0
    };
    checkWirePacket(2, 0x3d, cargoUpdate, sizeof(cargoUpdate));
    EquipDesc itemDesc;
    itemDesc.Count = 2;
    itemDesc.Health = 0.625f;
    itemDesc.ArchId = 0x1234u;
    itemDesc.Id = 0x5678u;
    itemDesc.bEquipped = 1;
    itemDesc.Hardpoint = "Hp";
    EquipDescVector equipmentVector;
    equipmentVector.add_equipment_item(itemDesc, false);
    const auto checkEquipMarshal = [&](const FRpcArg* args, unsigned argCount,
                                       const unsigned char* expected, unsigned size) {
        const unsigned opcode = expected[0];
        FPacketBase* packet = nullptr;
        require(serializer.Allocate(2, opcode, &packet) == 0 && packet, "allocate equipment packet");
        const auto* codec = RpcFindPayloadCodec(2, opcode);
        require(codec && codec->Marshal(packet, args, argCount), "marshal native equipment vector");
        unsigned char storage[64]{};
        auto* output = storage;
        unsigned encoded = 0;
        require(packet->Encode(&output, sizeof(storage), &encoded) == 0 &&
                encoded == size && std::memcmp(storage, expected, size) == 0,
                "native equipment vector keeps the wire layout");
        packet->Release();
    };
    const auto equipmentAddress = reinterpret_cast<FRpcArg>(&equipmentVector);
    const FRpcArg equipArgs[] = {1u, equipmentAddress};
    checkEquipMarshal(equipArgs, 2, equipmentBytes, sizeof(equipmentBytes));
    unsigned char cargoBytes[sizeof(equipmentBytes)];
    std::memcpy(cargoBytes, equipmentBytes, sizeof(cargoBytes));
    cargoBytes[0] = 0x25;
    checkEquipMarshal(equipArgs, 2, cargoBytes, sizeof(cargoBytes));
    const unsigned session = 1;
    const FRpcArg cargoArgs[] = {reinterpret_cast<FRpcArg>(&session), 0x89abcdefu,
                               equipmentAddress, 1u};
    const unsigned char filteredCargo[] = {0x3d, 2, 0xef, 0xcd, 0xab, 0x89, 1, 0, 0};
    checkEquipMarshal(cargoArgs, 4, filteredCargo, sizeof(filteredCargo));
    const unsigned char collisionGroups[] = {0x36, 3, 1, 0, 0x34, 0x12, 0, 0, 0x40, 0x3f};
    checkWirePacket(3, 0x36, collisionGroups, sizeof(collisionGroups));
    const unsigned char missionObjectives[] = {
        0x35, 2, 44, 0, 0, 0, 2, 0, 0, 0, 5, 0, 0, 0,
        2, 0, 0, 0, 'A', 0, 2, 0, 0, 0, 'B', 0,
        1, 2, 0, 0, 0, 'C', 0, 2, 2, 0, 0, 0, 'D', 0
    };
    checkWirePacket(2, 0x35, missionObjectives, sizeof(missionObjectives));

    const unsigned char damageObject[] = {
        0x05, 2, 0x78, 0x56, 0x34, 0x12, 1, 0x19, 0, 0, 0,
        0xef, 0xcd, 0xab, 0x89, 2, 0,
        1, 0, 1, 0, 0, 0, 0, 0x34, 0x12, 2, 0, 0, 0, 0x3f
    };
    checkWirePacket(2, 0x05, damageObject, sizeof(damageObject));

    const unsigned char tradeResponse[] = {0x27, 3, 3, 0, 0, 0, 0x11, 0, 0x33};
    const unsigned char emptyTradeResponse[] = {0x27, 3, 0, 0, 0, 0};
    checkWirePacket(3, 0x27, tradeResponse, sizeof(tradeResponse));
    checkWirePacket(3, 0x27, emptyTradeResponse, sizeof(emptyTradeResponse));

    // First exchange on a local session. The codec uses UTF-16 code units
    // on the wire, even though SLoginInfo carries native wchar_t strings.
    const unsigned char connectResponse[] = {1, 2, 1, 0, 0, 0};
    const unsigned char accountMissing[] = {2, 2, 2};
    const unsigned char loginAccepted[] = {2, 2, 3};
    checkWirePacket(2, 1, connectResponse, sizeof(connectResponse));
    checkWirePacket(2, 2, accountMissing, sizeof(accountMissing));
    checkWirePacket(2, 2, loginAccepted, sizeof(loginAccepted));

    SLoginInfo login{};
    PortableUtf16::CopyHost(login.AccountName, 40, L"Pilot", 40);
    PortableUtf16::CopyHost(login.Field_0xA0, 16, L"Q\U0001f680", 16);
    login.CreateFlag = 1;
    FPacketBase* loginPacket = nullptr;
    require(serializer.Allocate(3, 1, &loginPacket) == 0 && loginPacket, "create login packet");
    const auto* loginCodec = RpcFindServerCodec(3, 1);
    const FRpcArg loginArgs[] = {reinterpret_cast<FRpcArg>(&login)};
    require(loginCodec && loginCodec->Marshal(loginPacket, loginArgs, 1), "marshal login");
    const unsigned char loginBytes[] = {
        1, 3, 1, 5, 3, 'p', 0, 'i', 0, 'l', 0, 'o', 0, 't', 0, 'Q', 0, 0x3d, 0xd8, 0x80, 0xde
    };
    unsigned char loginStorage[64]{};
    auto* loginOutput = loginStorage;
    unsigned loginSize = 0;
    require(loginPacket->Encode(&loginOutput, sizeof(loginStorage), &loginSize) == 0 &&
            loginSize == sizeof(loginBytes) && std::memcmp(loginStorage, loginBytes, loginSize) == 0,
            "login uses UTF-16LE, lowercases the account, and preserves password case");
    loginPacket->Release();
    checkWirePacket(3, 1, loginBytes, sizeof(loginBytes));

    FPacketBase* trade = nullptr;
    require(serializer.Allocate(3, 0x27, &trade) == 0 && trade, "create trade response packet");
    const auto* tradeCodec = RpcFindServerCodec(3, 0x27);
    unsigned char responseData[] = {0x11, 0, 0x33};
    const FRpcArg tradeArgs[] = {reinterpret_cast<FRpcArg>(responseData), sizeof(responseData)};
    require(tradeCodec && tradeCodec->Marshal(trade, tradeArgs, 2), "marshal trade response");
    responseData[0] = 0;
    unsigned char tradeStorage[16]{};
    auto* tradeOutput = tradeStorage;
    unsigned tradeBytes = 0;
    require(trade->Encode(&tradeOutput, sizeof(tradeStorage), &tradeBytes) == 0 &&
            tradeBytes == sizeof(tradeResponse) &&
            std::memcmp(tradeStorage, tradeResponse, tradeBytes) == 0,
            "trade response writes the owned data after its length");
    trade->Release();

    const unsigned char playerListEntry[] = {
        0x52, 2, 1, 0, 0, 0, 0x78, 0x56, 0x34, 0x12, 1, 5,
        'A', 0, 0x16, 4, 0x3d, 0xd8, 0x80, 0xde, 0, 0
    };
    const unsigned char playerListClear[] = {0x52, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    const unsigned char playerListDrop[] = {0x52, 2, 2, 0, 0, 0, 0x78, 0x56, 0x34, 0x12, 0, 0};
    checkWirePacket(2, 0x52, playerListEntry, sizeof(playerListEntry));
    checkWirePacket(2, 0x52, playerListClear, sizeof(playerListClear));
    checkWirePacket(2, 0x52, playerListDrop, sizeof(playerListDrop));

    FPacketBase* player = nullptr;
    require(serializer.Allocate(2, 0x52, &player) == 0 && player, "create player list packet");
    const auto* playerCodec = RpcFindPayloadCodec(2, 0x52);
    wchar_t playerName[] = L"A\u0416\U0001f680";
    const FRpcArg playerArgs[] = {1, reinterpret_cast<FRpcArg>(playerName), 0x12345678, 1};
    require(playerCodec && playerCodec->Marshal(player, playerArgs, 4), "marshal player list entry");
    playerName[0] = L'B';
    unsigned char playerStorage[64]{};
    auto* playerOutput = playerStorage;
    unsigned playerBytes = 0;
    require(player->Encode(&playerOutput, sizeof(playerStorage), &playerBytes) == 0 &&
            playerBytes == sizeof(playerListEntry) &&
            std::memcmp(playerStorage, playerListEntry, playerBytes) == 0,
            "player list owns the UTF-16 name and encodes it exactly");
    player->Release();

    FPacketBase* save = nullptr;
    FPacketBase* incomingSave = nullptr;
    require(serializer.Allocate(3, 0x1e, &save) == 0 && save, "create save-game packet");
    require(serializer.Allocate(3, 0x1e, &incomingSave) == 0 && incomingSave, "create incoming save-game packet");
    CHARACTER_ID saveId;
    std::strcpy(saveId.Buffer, "example");
    const wchar_t saveDescription[] = L"A\u0416\U0001f680";
    FRpcArg saveArgs[] = {reinterpret_cast<FRpcArg>(&saveId), reinterpret_cast<FRpcArg>(saveDescription)};
    const auto* saveCodec = RpcFindServerCodec(3, 0x1e);
    const auto* savePayload = reinterpret_cast<const FPayloadClientSaveGame*>(save->Payload());
    require(saveCodec && saveCodec->Marshal(save, saveArgs, 2), "marshal save-game arguments");
    require(std::strcmp(savePayload->CharacterId.Buffer, "example") == 0 &&
            PortableUtf16::Decode(savePayload->Description).c_str() == std::wstring_view(saveDescription),
            "save-game packet copies the local ID and the full description");
    unsigned char saveBytes[32]{};
    auto* saveOutput = saveBytes;
    unsigned saveLength = 0;
    const unsigned char expectedSave[] = {0x1e, 3, 5, 0, 0, 0, 'A', 0, 0x16, 4, 0x3d, 0xd8, 0x80, 0xde, 0, 0};
    require(save->Encode(&saveOutput, sizeof(saveBytes), &saveLength) == 0 &&
            saveLength == sizeof(expectedSave) && std::memcmp(saveBytes, expectedSave, saveLength) == 0,
            "save-game wire length counts UTF-16 units including NUL");
    require(incomingSave->Decode(saveBytes + 2, saveLength - 2, &saveLength) == 0 &&
            saveLength == sizeof(expectedSave) - 2, "decode save-game description");
    const auto* incomingPayload = reinterpret_cast<const FPayloadClientSaveGame*>(incomingSave->Payload());
    require(incomingPayload->CharacterId.Buffer[0] == 0 && incomingPayload->Description == savePayload->Description,
            "the wire format sends the description alone");
    saveArgs[1] = reinterpret_cast<FRpcArg>(L"");
    require(saveCodec->Marshal(save, saveArgs, 2) && savePayload->Description.size() == 1 &&
            savePayload->Description.front() == u'\0', "empty description retains its terminator");
    saveArgs[1] = 0;
    require(saveCodec->Marshal(save, saveArgs, 2) && savePayload->Description.empty(),
            "absent description has zero code units");
    incomingSave->Release();
    save->Release();

    FPacketBase* script = nullptr;
    require(serializer.Allocate(2, 0x32, &script) == 0 && script, "create space script packet");
    const auto* scriptPayload = reinterpret_cast<const FPayloadServerRequestSpaceScript*>(script->Payload());
    const unsigned char scriptBody[] = {42, 0, 0, 0, 4, 0, 0, 0, 'i', 'n', 't', 0};
    unsigned scriptLength = 0;
    require(script->Decode(scriptBody, sizeof(scriptBody), &scriptLength) == 0 &&
            scriptLength == sizeof(scriptBody), "decode space script into fresh packet");
    require(scriptPayload->Field_0x00 == 42 && scriptPayload->NameSize == 4 &&
            std::strcmp(scriptPayload->Name, "int") == 0, "space script packet owns the name");
    const unsigned char emptyScriptBody[] = {43, 0, 0, 0, 0, 0, 0, 0};
    require(script->Decode(emptyScriptBody, sizeof(emptyScriptBody), &scriptLength) == 0 &&
            scriptPayload->Name == nullptr && scriptPayload->NameSize == 0, "clear the prior space script name");
    script->Release();

    FPacketBase* weaponGroup = nullptr;
    FPacketBase* decodedGroup = nullptr;
    require(serializer.Allocate(1, 0x11, &weaponGroup) == 0 && weaponGroup, "create weapon group packet");
    require(serializer.Allocate(1, 0x11, &decodedGroup) == 0 && decodedGroup, "create incoming weapon group packet");
    char groups[] = "1,2";
    const FRpcArg groupArgs[] = {1u, reinterpret_cast<FRpcArg>(groups), 3u};
    const auto* groupCodec = RpcFindPayloadCodec(1, 0x11);
    require(groupCodec && groupCodec->Marshal(weaponGroup, groupArgs, 3), "marshal borrowed weapon group");
    unsigned char groupBytes[16]{};
    auto* groupOutput = groupBytes;
    unsigned groupLength = 0;
    require(weaponGroup->Encode(&groupOutput, sizeof(groupBytes), &groupLength) == 0, "encode weapon group");
    const unsigned char expectedGroup[] = {0x11, 1, 3, 0, 0, 0, '1', ',', '2'};
    require(groupLength == sizeof(expectedGroup) &&
            std::memcmp(groupBytes, expectedGroup, sizeof(expectedGroup)) == 0, "weapon group wire bytes");
    require(decodedGroup->Decode(groupBytes + 2, groupLength - 2, &groupLength) == 0 &&
            groupLength == sizeof(expectedGroup) - 2, "decode weapon group");
    const auto* group = reinterpret_cast<const FPayloadCommonBuffer*>(decodedGroup->Payload());
    require(group->bOwnsBuffer && group->Size == 3 && std::strcmp(static_cast<const char*>(group->Buffer), groups) == 0,
            "incoming weapon group owns a terminated copy");
    decodedGroup->Release();
    weaponGroup->Release();

    FPacketBase* item = nullptr;
    require(serializer.Allocate(3, 0x18, &item) == 0 && item, "create add-item packet");
    const char hardpoint[] = "HpWeapon01";
    const FRpcArg itemArgs[] = {
        0x87654321u, reinterpret_cast<FRpcArg>(hardpoint), 2u,
        RpcArgFloatBits(0.625f), 1u
    };
    const auto* addItem = RpcFindServerCodec(3, 0x18);
    require(addItem && addItem->Marshal(item, itemArgs, 5), "marshal typed equipment arguments");
    const auto* equipment = reinterpret_cast<const FPayloadClientReqAddItem*>(item->Payload());
    require(equipment->ArchId == 0x87654321u && equipment->Count == 2 &&
            equipment->Health == 0.625f && equipment->bMounted == 1,
            "add-item scalars retain their original values");
    require(equipment->HardpointSize == sizeof(hardpoint) &&
            std::strcmp(equipment->Hardpoint, hardpoint) == 0, "copy hardpoint from native address");
    item->Release();

    FPacketBase *packet = nullptr, *decoded = nullptr;
    require(serializer.Allocate(3,0x39,&packet) == 0 && packet, "create actual outgoing packet");
    require(serializer.Allocate(3,0x39,&decoded) == 0 && decoded, "create actual incoming packet");
    const auto name = PortableUtf16::Encode(L"A\u0416\U0001f680");
    auto* payload = reinterpret_cast<FPayloadClientCreateNewChar*>(packet->Payload());
    std::fill(std::begin(payload->Name),std::end(payload->Name),char16_t{});
    std::copy(name.begin(),name.end(),payload->Name);
    payload->Field_0x80 = 0x12345678; payload->Field_0x84 = 0x87654321;
    payload->Field_0x88 = 0x01020304; payload->Field_0x8c = 0xaabbccdd;
    const auto* codec = RpcFindServerCodec(3,0x39);
    require(codec && codec->Marshal && codec->Deliver,"actual typed create-character codec");
    SCreateCharacterInfo info{};
    PortableUtf16::CopyHost(info.Name,24,L"A\u0416\U0001f680",24);
    info.Field_0x30 = 0x12345678; info.Field_0x34 = 0x87654321;
    info.Field_0x38 = 0x01020304; info.Field_0x3c = 0xaabbccdd;
    const FRpcArg args[] = {reinterpret_cast<FRpcArg>(&info)};
    require(codec->Marshal(packet,args,1),"actual native host-to-payload marshal");
    require(std::u16string(payload->Name) == name,"typed marshal preserves supplementary character");
    std::fill(std::begin(info.Name),std::end(info.Name),L'x');
    require(!codec->Marshal(packet,args,1),"unterminated native name rejected");
    info.Name[23] = 0; info.Name[22] = L'\U0001f680';
    require(!codec->Marshal(packet,args,1),"retail UTF-16 unit budget enforced");
    unsigned char storage[1024]{}; auto* buffer = storage; unsigned length = 0;
    require(packet->Encode(&buffer,sizeof(storage),&length) == 0,"real packet encoder");
    require(length == 2+2+name.size()*2+16,"retail UTF-16 packet size");
    require(storage[0] == 0x39 && storage[1] == 3 && storage[2] == 4 && storage[3] == 0,
            "golden packet routing and UTF-16 unit count");
    require(std::memcmp(storage+4,"A\0\x16\x04\x3d\xd8\x80\xde",8) == 0,"golden UTF-16LE bytes");
    unsigned used = 0;
    require(decoded->Decode(storage+2,length-2,&used) == 0 && used == length-2,"actual decoder");
    auto* result = reinterpret_cast<FPayloadClientCreateNewChar*>(decoded->Payload());
    require(std::u16string(result->Name) == name,"native UTF-16 payload roundtrip");
    require(result->Field_0x80 == 0x12345678 && result->Field_0x84 == 0x87654321 &&
            result->Field_0x88 == 0x01020304 && result->Field_0x8c == 0xaabbccdd,"four retail dwords");
    for (unsigned size = 0; size < length-2; ++size)
        require(decoded->Decode(storage+2,size,&used) == FRpcMarshalStream::kDecodeOverrun,"every truncated body rejected");

    std::fill(std::begin(payload->Name),std::end(payload->Name),u'x');
    require(packet->Encode(&buffer,sizeof(storage),&used) == FRpcMarshalStream::kEncodeOverflow,
            "unterminated wire name rejected");
    payload->Name[63] = 0;
    require(!codec->Deliver(packet,server,1),"oversized wire name rejected before real server call");
    // A valid network string can still exceed the fixed payload name field.
    // The native decoder rejects it rather than overwriting the packet.
    storage[0] = 64; storage[1] = 0;
    for (unsigned i=0; i<64; ++i) { storage[2+2*i]='x'; storage[3+2*i]=0; }
    require(decoded->Decode(storage,147,&used) == FRpcMarshalStream::kDecodeOverrun,
            "oversized network name rejected without packet overflow");

    FPacketBase base(0);
    FRpcMarshalStream out(base,storage,sizeof(storage));
    require(out.PutWideString(L"\u0416\U0001f680"),"native wide stream encoder");
    const unsigned bytes = out.Length();
    FRpcMarshalStream in(base,storage,bytes+1);
    wchar_t* text = nullptr;
    require(in.GetWideString(text) && text && std::wstring(text) == L"\u0416\U0001f680","native host stream roundtrip");
    ::operator delete(text);
    FRpcMarshalStream exact(base,storage,bytes);
    require(!exact.GetWideString(text),"retail strict end-of-buffer rejection");
    storage[0] = storage[1] = 0;
    FRpcMarshalStream empty(base,storage,4);
    const std::uintptr_t pointer = base.MarshalPtr;
    text = reinterpret_cast<wchar_t*>(1);
    require(empty.GetWideString(text) && !text && base.MarshalPtr == pointer && empty.Length() == 2,
            "retail empty-string pointer/cursor asymmetry");

    packet->Release(); decoded->Release();
    fl_port::unload_module(*serverModule); fl_port::unload_module(*proxyModule);
    std::printf("native rpclocal: %u checks passed\n",checks);
}
