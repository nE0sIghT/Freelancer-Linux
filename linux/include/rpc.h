#pragma once
#include "linux_port/windows.h"
#include "linux_port/native_primitives.h"

using UUID = GUID;
using RPC_STATUS = LONG;
#ifndef RPC_S_OK
#define RPC_S_OK 0
#define RPC_S_INVALID_ARG 87
#endif

inline RPC_STATUS UuidCreate(UUID* value)
{
    if (!value) return RPC_S_INVALID_ARG;
    static_assert(sizeof(UUID) == 16, "UUID crosses the isolated native primitive boundary");
    return static_cast<RPC_STATUS>(fl_uuid_create(value));
}
