// Freelancer Decomp: a reimplementation of the Freelancer (2003) game client and engine,
// faithful to the behaviour of the original game.
// This file was reconstructed by reverse engineering the binaries of Freelancer 1.1,
// developed by Digital Anvil.
// Author: Giperion.

#include "effect_type_list.h"
#include "effect_base.h"

FEffectTypeBucket G_EffectTypeBuckets[kEffectTypeBucketCount] = {};

void EffectTypeListLink(void* Effect)
{
    auto* const Node = static_cast<FEffectBase*>(Effect);
    if (Node->LinkSelf != nullptr || (Node->Flags08 & 2u) != 0)
        return;

    auto& Bucket = G_EffectTypeBuckets[Node->EffectTypeId];
    Node->LinkSelf = Node;
    Node->LinkPrev = nullptr;
    Node->LinkNext = Bucket.Head;
    if (Bucket.Head != nullptr)
        Bucket.Head->LinkPrev = Node;
    else
        Bucket.Tail = Node;
    Bucket.Head = Node;
    ++Bucket.Count;
    Node->AddRef();
}

void EffectTypeListUnlinkAndRelease(void* Effect)
{
    auto* const Node = static_cast<FEffectBase*>(Effect);
    if (Node->LinkSelf == nullptr)
        return;

    auto& Bucket = G_EffectTypeBuckets[Node->EffectTypeId];
    Node->LinkSelf = nullptr;
    if (Node->LinkPrev != nullptr)
        Node->LinkPrev->LinkNext = Node->LinkNext;
    else
        Bucket.Head = Node->LinkNext;
    if (Node->LinkNext != nullptr)
        Node->LinkNext->LinkPrev = Node->LinkPrev;
    else
        Bucket.Tail = Node->LinkPrev;
    Node->LinkPrev = nullptr;
    Node->LinkNext = nullptr;
    --Bucket.Count;
    Node->Release();
}

void EffectTypeListKillAll()
{
    for (auto& Bucket : G_EffectTypeBuckets)
    {
        while (Bucket.Head != nullptr)
        {
            FEffectBase* const Effect = Bucket.Head;
            Effect->Kill();
            EffectTypeListUnlinkAndRelease(Effect);
        }
    }
}
