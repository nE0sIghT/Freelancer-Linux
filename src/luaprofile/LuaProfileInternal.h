// Freelancer Decomp: a reimplementation of the Freelancer (2003) game client and engine,
// faithful to the behaviour of the original game.
// This file was reconstructed by reverse engineering the binaries of Freelancer 1.1,
// developed by Digital Anvil.
// Author: Giperion.

#pragma once

#include "luaprofile.h"

// luaprofile.dll internals. The ABI other modules see is src/include/luaprofile.h.

static const unsigned int kRegisterPriority = 0x40000000u;

static const char kComponentName[] = "ILua";
static const unsigned int kIidComponentFactoryBytes = 23;

static const char kInnerILua[] = "ILua";
static const char kInnerProfileParser[] = "IProfileParser";
static const char kInnerAggregate[] = "IAggregateComponent";

static_assert(sizeof(Iids::ComponentFactory) == kIidComponentFactoryBytes, "cmpsb ECX=0x17");
static_assert(sizeof(kComponentName) == 5, "ILua + NUL");

struct FSectionHandle
{
    FSectionHandle* Next;
    int LuaRef;
};

static_assert(sizeof(FSectionHandle) == (sizeof(void*) == 4 ? 8 : 16), "section handle extent");
