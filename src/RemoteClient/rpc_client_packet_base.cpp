// Freelancer Decomp: a reimplementation of the Freelancer (2003) game client and engine,
// faithful to the behaviour of the original game.
// This file was reconstructed by reverse engineering the binaries of Freelancer 1.1,
// developed by Digital Anvil.
// Author: Giperion.

#include "rpc_packet_codec.h"

FRpcRefObject::~FRpcRefObject() {}

unsigned int FRpcRefObject::Release() {
    if (UsageCount == 0) return 0;
    if (--UsageCount == 0) {
        delete this;
        return 0;
    }
    return UsageCount;
}

FPacketBase::FPacketBase(unsigned int InPacketId) {
    Field_0x08 = nullptr;
    PacketId = InPacketId;
    MarshalCursor = 0;
    MarshalError = 0;
}

FPacketBase::~FPacketBase() {}

unsigned int FPacketBase::Encode(unsigned char** BufferHolder, unsigned int Capacity, unsigned int* OutLength) {
    // 06b4e7b0: inline entry, cached header commit, Error=0, OutLength, stats, 0.
    FRpcWireStream Stream(*this, BufferHolder, Capacity);
    Stream.PutHeader();
    return Stream.FinishEncodeSuccess(OutLength);
}
unsigned int FPacketBase::Decode(const unsigned char* Buffer, unsigned int Size, unsigned int* OutLength) {
    FRpcWireStream Stream(*this, const_cast<unsigned char*>(Buffer), Size);
    return Stream.Finish(OutLength, false);
}

void FPacketBase::Dump(std::ostream& Out) const {}
