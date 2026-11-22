// Freelancer Decomp: a reimplementation of the Freelancer (2003) game client and engine,
// faithful to the behaviour of the original game.
// This file was reconstructed by reverse engineering the binaries of Freelancer 1.1,
// developed by Digital Anvil.
// Author: Giperion.

#include "rpc_packet_codec.h"

namespace {
// A distinct private global in each Remote DLL, as in both retail images.
std::map<unsigned int, FRpcWireStats> GRemoteWireStats;
}

std::map<unsigned int, FRpcWireStats>& RpcRemoteWireStats() {
    return GRemoteWireStats;
}

FRpcWireStats* RpcFindRemoteWireStats(unsigned int PacketId) {
    return &GRemoteWireStats[PacketId];
}
