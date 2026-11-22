// Freelancer Decomp: a reimplementation of the Freelancer (2003) game client and engine,
// faithful to the behaviour of the original game.
// This file was reconstructed by reverse engineering the binaries of Freelancer 1.1,
// developed by Digital Anvil.
// Author: Giperion.

#include "rpc_packet_codec.h"
#include "rpc_login_codec.h"
#include <ostream>

// CLIENT_LOGIN: native packet constructor leaves both string buffers and the
// creation byte for the sender/decoder. It does not add synthetic defaults.
FRpcClientLoginPacket::FRpcClientLoginPacket() : FPacketBase(0x30001u) {}

// Adapt the shared login field codec to the remote stream's original block API.
struct FRemoteLoginStream {
    FRpcWireStream& Stream;
    bool PutByte(unsigned char value) { return Stream.Put(&value, 1u); }
    bool PutBytes(const void* data, unsigned int count) { return Stream.PutBlock(data, count); }
    bool GetByte(unsigned char& value) { return Stream.Get(&value, 1u); }
    bool GetBytes(void* data, unsigned int count) { return Stream.Get(data, count); }
};

unsigned int FRpcClientLoginPacket::Encode(unsigned char** BufferHolder,
    unsigned int Capacity, unsigned int* OutLength) {
    FRpcWireStream stream(*this, BufferHolder, Capacity);
    stream.PutHeader();
    FRemoteLoginStream adapter{stream};
    FPayloadClientLogin payload{};
    std::memcpy(payload.AccountName, AccountName, sizeof(AccountName));
    std::memcpy(payload.Password, Field_0x220, sizeof(Field_0x220));
    payload.CreateFlag = CreateFlag;
    const bool success = RpcLoginCodec::Encode(payload, adapter);
    // Preserve in-place lowercasing, including failure after the length bytes.
    std::memcpy(AccountName, payload.AccountName, sizeof(AccountName));
    if (!success) return 0x16u;
    return stream.FinishEncodeSuccess(OutLength);
}

unsigned int FRpcClientLoginPacket::Decode(const unsigned char* Buffer,
    unsigned int Size, unsigned int* OutLength) {
    FRpcWireStream stream(*this, const_cast<unsigned char*>(Buffer), Size);
    FRemoteLoginStream adapter{stream};
    FPayloadClientLogin payload{};
    const bool success = RpcLoginCodec::Decode(payload, adapter);
    std::memcpy(AccountName, payload.AccountName, sizeof(AccountName));
    std::memcpy(Field_0x220, payload.Password, sizeof(Field_0x220));
    CreateFlag = payload.CreateFlag;
    Padding[0] = 0; // Original decoder leaves Padding[1..2] untouched.
    if (!success) return MarshalError;
    return stream.Finish(OutLength, false);
}

void FRpcClientLoginPacket::Dump(std::ostream& Out) const {
    Out << "   Account: " << static_cast<const void*>(AccountName) << "\n";
}
