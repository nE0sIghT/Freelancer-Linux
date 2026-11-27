// Freelancer Decomp: a reimplementation of the Freelancer (2003) game client and engine,
// faithful to the behaviour of the original game.
// This file was reconstructed by reverse engineering the binaries of Freelancer 1.1,
// developed by Digital Anvil.
// Author: Giperion.

#pragma once

struct FEffectBase;

// Live per-type effect lists, ordered newest first.
constexpr int kEffectTypeBucketCount = 0x2f;

struct FEffectTypeBucket
{
    int Count;
    FEffectBase* Head;
    FEffectBase* Tail;
};

extern FEffectTypeBucket G_EffectTypeBuckets[kEffectTypeBucketCount];

// FUN_004f7af0: the list owns one reference to each linked effect.
void EffectTypeListLink(void* Effect);

// FUN_004f7910 / FUN_004f716a / FUN_004f73ea: drop the list's reference.
void EffectTypeListUnlinkAndRelease(void* Effect);

// FUN_004f73c0: kill and unlink each live effect.
void EffectTypeListKillAll();
