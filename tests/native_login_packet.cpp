#include "rpc_packet_codec.h"
#include "rpc_login_codec.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>

static void require(bool condition, const char* message)
{
    if (!condition) { std::fprintf(stderr, "native login packet: %s\n", message); std::abort(); }
}

int main()
{
    FRpcClientLoginPacket packet;
    const auto name = PortableUtf16::Encode(L"TeSt\u0416\U0001043a");
    const auto password = PortableUtf16::Encode(L"PaSs");
    std::memset(packet.AccountName, 0, sizeof(packet.AccountName));
    std::memset(packet.Field_0x220, 0, sizeof(packet.Field_0x220));
    PortableUtf16::WriteLE(packet.AccountName, name);
    PortableUtf16::WriteLE(packet.Field_0x220, password);
    packet.CreateFlag = 0xff;
    unsigned char storage[1024]{};
    auto* buffer = storage;
    unsigned length = 0;
    require(packet.Encode(&buffer, sizeof(storage), &length) == 0, "actual packet Encode");
    require(length == 2 + 3 + name.size() * 2 + password.size() * 2, "network size");
    require(storage[0] == 1 && storage[1] == 3 && storage[2] == 0xff &&
            storage[3] == name.size() && storage[4] == password.size(), "channel/opcode/flag/lengths");
    require(storage[5] == 't' && storage[6] == 0, "native in-place lowercasing");

    FRpcClientLoginPacket decoded;
    decoded.Padding[1] = 0xa5;
    decoded.Padding[2] = 0x5a;
    unsigned used = 0;
    require(decoded.Decode(storage + 2, length - 2, &used) == 0 && used == length - 2,
            "actual packet Decode consumes body after transport header");
    FPayloadClientLogin payload{};
    std::memcpy(payload.AccountName, decoded.AccountName, sizeof(payload.AccountName));
    std::memcpy(payload.Password, decoded.Field_0x220, sizeof(payload.Password));
    payload.CreateFlag = decoded.CreateFlag;
    SLoginInfo info{};
    RpcLoginCodec::Unpack(payload, info);
    require(std::wstring(info.AccountName) == L"test\u0416\U0001043a" &&
            std::wstring(info.Field_0xA0) == L"PaSs" && info.CreateFlag == 0xff,
            "typed server argument after native packet round-trip");
    require(decoded.Padding[1] == 0xa5 && decoded.Padding[2] == 0x5a, "native padding retention");
    for (unsigned size = 0; size < length - 2; ++size)
    {
        unsigned untouched = 0xfeed;
        require(decoded.Decode(storage + 2, size, &untouched) == 0x17 && untouched == 0xfeed,
                "actual decoder truncation errors leave output length alone");
    }
    std::puts("Actual RemoteCommon login packet encode/decode passed");
}
