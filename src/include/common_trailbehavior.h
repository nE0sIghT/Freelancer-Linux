// Freelancer Decomp: a reimplementation of the Freelancer (2003) game client and engine,
// faithful to the behaviour of the original game.
// This file was reconstructed by reverse engineering the binaries of Freelancer 1.1,
// developed by Digital Anvil.
// Author: Giperion.

#pragma once

#include "common_exports.h"
#include "common_behavior.h"  // Behavior
#include "common_goods.h"     // BaseWatcher
#include "common_idea.h"      // MatchThrottle2Idea, FaceIdea, MoveIdea, AfterburnerIdea

#include <cstddef>

class IBehaviorManager;
class SystemManager;
struct IObjRW;

// ============================================================================
// TrailBehavior -- behavior type 3 ("Trail", GDescTrail in common_behaviortypes.cpp). RTTI: COL
// .rdata:063a8f24 at vftable-4 names ".?AVTrailBehavior@@"; its ClassHierarchyDescriptor
// (063a8f14, numBaseClasses 2) is [TrailBehavior, Behavior], single inheritance at offset 0.
//
// Re-ported from the listing 2026-10-08 (claude-code:cmn-ai5). Until then the slot-4 body
// lived in the destructor, slots 3/5/6/8/10/12/14 were unbound members or missing, the
// +0x2c sub-object was the invented FormationMoveFx, the +0x1c0 AfterburnerIdea was a byte
// buffer, and Update ran on no-op stand-ins.
//
// Constructor FUN_062ca350 builds, in this order (EH states 0..4):
//   +0x02c  MatchThrottle2Idea  FUN_062d5aa0
//   +0x088  FaceIdea            FUN_062d6750
//   +0x148  MoveIdea            FUN_062d4e60
//   +0x1c0  AfterburnerIdea     FUN_062da500
// then the bare BaseWatcher at +0x1d4 (EH state 5), the vptr 0639fa6c and its scalars.
//
// Vtable .rdata:0639fa6c, 27 slots. Overrides of Behavior's table (vtd.py, raw .rdata):
//    0  FUN_062ca4a0  scalar-deleting dtor around FUN_062ca4c0
//    1  LAB_062ca570  SetContext
//    3  LAB_062ca640  Slot3
//    4  FUN_062ca7b0  Slot4
//    5  LAB_062ca820  Slot5
//    6  LAB_062ca940  evaluate
//    7  LAB_062caa60  Slot7 (the per-tick update)
//    8  LAB_062caa40  Slot8
//   10  LAB_062cb110  Slot10
//   12  FUN_062cb170  set_direction
//   14  LAB_062cb2a0  set_cruise
// Every other slot is Behavior's own entry.
// ============================================================================
class TrailBehavior : public Behavior
{
public:
    // FUN_062ca350 (.text:062ca350-062ca496).
    explicit TrailBehavior(int InTypeId);
    // FUN_062ca4c0: set_pointer(0) on +0x1d4, +0x15c (MoveIdea's watcher), +0x9c (FaceIdea's)
    // and +0x40 (MatchThrottle2Idea's) -- the members' own destructors in reverse order --
    // then FUN_062d2080 (~Behavior).
    ~TrailBehavior() override;

    TrailBehavior(TrailBehavior const&) = delete;
    TrailBehavior& operator=(TrailBehavior const&) = delete;

    // Slot 1, LAB_062ca570 (RET 0xc).
    bool SetContext(void* Owner, void* Manager, void* Sys) override;
    // Slot 3, LAB_062ca640 (RET 0): re-arm from the personality's TrailUseStruct.
    void Slot3() override;
    // Slot 4, FUN_062ca7b0 (RET 0): release everything, then Behavior::Slot4.
    void Slot4() override;
    // Slot 5, LAB_062ca820 (RET 4, argument unread). Result stored at +0x0c.
    int Slot5(float Unused) override;
    // Slot 6, LAB_062ca940 (RET 4, argument unread): retarget the owner's target for the
    // player trail.
    EvaluateResult evaluate(unsigned int Context) override;
    // Slot 7, LAB_062caa60 (516 instructions). Result stored at +0x10.
    int Slot7() override;
    // Slot 8, LAB_062caa40 (RET 0): MatchThrottle2Idea::Slot2(DeltaTime) while it drives.
    void Slot8() override;
    // Slot 10, LAB_062cb110 (RET 4): take the DirectiveTrailOp's target and distance.
    bool Slot10(void* DirectiveOp) override;
    // Slot 12, FUN_062cb170 (RET 4).
    void set_direction(Vector const& Dir) override;
    // Slot 14, LAB_062cb2a0: `ADD ECX,0x2c; JMP FUN_062d6700` -- MatchThrottle2Idea::SetFlag38.
    void set_cruise(bool bOn) override;

    // block retired by the amd64-behavior-native-storage hoist: +0x04..+0x2b now live on Behavior

    // ---- TrailBehavior's own fields ----
    MatchThrottle2Idea MatchThrottle; // +0x2c
    FaceIdea Face;                  // +0x88
    MoveIdea Move;                  // +0x148
    AfterburnerIdea Afterburner;    // +0x1c0
    BaseWatcher DirectiveTarget;    // +0x1d4, Slot10's DirectiveTrailOp target
    unsigned LeaderId1dc;           // +0x1dc, id of the ship last trailed (Slot3 / Slot7)
    unsigned char bHasDirectiveTarget1e0; // +0x1e0, Slot10 sets, SetContext / Slot4 clear
    unsigned char Pad1e1[3];
    float TrailOffset1e4;           // +0x1e4, ctor 0; Slot7: leader extent + TrailDistance1e8
    float TrailDistance1e8;         // +0x1e8, ctor 50.0f; op +0x10, set_direction z, TrailParams.TrailDistance
    unsigned char bLagging1ec;      // +0x1ec, not written by the ctor; Slot3 clears
    unsigned char Pad1ed[3];
    float FacingCos1f0;             // +0x1f0, ctor cos(pi/6); Slot3 cos(TrailParams.TrailLockConeAngle)
    float LagTimer1f4;              // +0x1f4, not written by the ctor; Slot3 clears
    float AxisTimer1f8;             // +0x1f8, not written by the ctor; Slot3 clears
    float LagTime1fc;               // +0x1fc, ctor 2.5f; TrailParams.TrailBreakTime
    float AxisPause200;             // +0x200, ctor 5.0f; never reloaded
    float AxisTime204;              // +0x204, ctor 3.0f; TrailParams.TrailMinNoLockTime
    float AxisZ208;                 // +0x208, ctor 0; TrailParams.TrailBreakRollThrottle
    unsigned char bAfterburner20c;  // +0x20c, ctor 0; TrailParams.bTrailBreakAfterburner
    unsigned char Pad20d[3];
    float Scale210;                 // +0x210, ctor 1.0f; TrailParams.TrailMaxTurnThrottle (also FaceIdea +0x94)
    unsigned char bAxisArmed214;    // +0x214, ctor 0
    unsigned char Pad215[3];
    float SightTimer218;            // +0x218, not written by the ctor; Slot3 clears
    float SightTime21c;             // +0x21c, ctor 4.0f
    float TrailExtent220;           // +0x220, not written by the ctor; Slot7
    float Field224;                 // +0x224, ctor 0x3d1de9e7; no reader in this class's code
    float Field228;                 // +0x228, ctor 400.0f; no reader in this class's code
    unsigned char bDirectionSet22c; // +0x22c, set_direction sets, ctor / Slot3 clear
    unsigned char Pad22d[3];
    float DirectionX230;            // +0x230, set_direction: -Dir.y normalised, clamped [-1,1]
    float DirectionY234;            // +0x234, set_direction: -Dir.x normalised, clamped [-1,1]
    float DirectionZ238;            // +0x238, set_direction: 0
    unsigned char bMatchThrottle23c; // +0x23c, Slot7: the MatchThrottle2Idea is driving
    unsigned char Pad23d[3];
    float Field240;                 // +0x240, ctor 20.0f; no reader in this class's code
    float CatchUpRange244;          // +0x244, ctor 1500.0f; handed to MatchThrottle2Idea
};

static_assert(offsetof(TrailBehavior, TypeId) == (sizeof(void*) == 4 ? 0x04 : 0x08), "TrailBehavior::TypeId offset");
static_assert(offsetof(TrailBehavior, ModeSelector0xc) == (sizeof(void*) == 4 ? 0x0c : 0x10), "TrailBehavior::ModeSelector0xc offset");
static_assert(offsetof(TrailBehavior, UpdateResult10) == (sizeof(void*) == 4 ? 0x10 : 0x14), "TrailBehavior::UpdateResult10 offset");
static_assert(offsetof(TrailBehavior, OwnerContext) == (sizeof(void*) == 4 ? 0x14 : 0x18), "TrailBehavior::OwnerContext offset");
static_assert(offsetof(TrailBehavior, DeltaTime) == (sizeof(void*) == 4 ? 0x1c : 0x28), "TrailBehavior::DeltaTime offset");
static_assert(offsetof(TrailBehavior, BehaviorMgrPtr) == (sizeof(void*) == 4 ? 0x20 : 0x30), "TrailBehavior::BehaviorMgrPtr offset");
static_assert(offsetof(TrailBehavior, NavHelper) == (sizeof(void*) == 4 ? 0x24 : 0x38), "TrailBehavior::NavHelper offset");
static_assert(offsetof(TrailBehavior, Flags28) == (sizeof(void*) == 4 ? 0x28 : 0x40), "TrailBehavior::Flags28 offset");
static_assert(offsetof(TrailBehavior, Flag29) == (sizeof(void*) == 4 ? 0x29 : 0x41), "TrailBehavior::Flag29 offset");
static_assert(offsetof(TrailBehavior, MatchThrottle) == (sizeof(void*) == 4 ? 0x2c : 0x48));
static_assert(offsetof(TrailBehavior, Face) == (sizeof(void*) == 4 ? 0x88 : 0xc0));
static_assert(offsetof(TrailBehavior, Move) == (sizeof(void*) == 4 ? 0x148 : 0x1a0));
static_assert(offsetof(TrailBehavior, Afterburner) == (sizeof(void*) == 4 ? 0x1c0 : 0x248));
static_assert(offsetof(TrailBehavior, DirectiveTarget) == (sizeof(void*) == 4 ? 0x1d4 : 0x270));
static_assert(offsetof(TrailBehavior, LeaderId1dc) == (sizeof(void*) == 4 ? 0x1dc : 0x280));
static_assert(offsetof(TrailBehavior, bHasDirectiveTarget1e0) == (sizeof(void*) == 4 ? 0x1e0 : 0x284));
static_assert(offsetof(TrailBehavior, TrailOffset1e4) == (sizeof(void*) == 4 ? 0x1e4 : 0x288));
static_assert(offsetof(TrailBehavior, TrailDistance1e8) == (sizeof(void*) == 4 ? 0x1e8 : 0x28c));
static_assert(offsetof(TrailBehavior, bLagging1ec) == (sizeof(void*) == 4 ? 0x1ec : 0x290));
static_assert(offsetof(TrailBehavior, FacingCos1f0) == (sizeof(void*) == 4 ? 0x1f0 : 0x294));
static_assert(offsetof(TrailBehavior, LagTimer1f4) == (sizeof(void*) == 4 ? 0x1f4 : 0x298));
static_assert(offsetof(TrailBehavior, AxisTimer1f8) == (sizeof(void*) == 4 ? 0x1f8 : 0x29c));
static_assert(offsetof(TrailBehavior, LagTime1fc) == (sizeof(void*) == 4 ? 0x1fc : 0x2a0));
static_assert(offsetof(TrailBehavior, AxisPause200) == (sizeof(void*) == 4 ? 0x200 : 0x2a4));
static_assert(offsetof(TrailBehavior, AxisTime204) == (sizeof(void*) == 4 ? 0x204 : 0x2a8));
static_assert(offsetof(TrailBehavior, AxisZ208) == (sizeof(void*) == 4 ? 0x208 : 0x2ac));
static_assert(offsetof(TrailBehavior, bAfterburner20c) == (sizeof(void*) == 4 ? 0x20c : 0x2b0));
static_assert(offsetof(TrailBehavior, Scale210) == (sizeof(void*) == 4 ? 0x210 : 0x2b4));
static_assert(offsetof(TrailBehavior, bAxisArmed214) == (sizeof(void*) == 4 ? 0x214 : 0x2b8));
static_assert(offsetof(TrailBehavior, SightTimer218) == (sizeof(void*) == 4 ? 0x218 : 0x2bc));
static_assert(offsetof(TrailBehavior, SightTime21c) == (sizeof(void*) == 4 ? 0x21c : 0x2c0));
static_assert(offsetof(TrailBehavior, TrailExtent220) == (sizeof(void*) == 4 ? 0x220 : 0x2c4));
static_assert(offsetof(TrailBehavior, Field224) == (sizeof(void*) == 4 ? 0x224 : 0x2c8));
static_assert(offsetof(TrailBehavior, Field228) == (sizeof(void*) == 4 ? 0x228 : 0x2cc));
static_assert(offsetof(TrailBehavior, bDirectionSet22c) == (sizeof(void*) == 4 ? 0x22c : 0x2d0));
static_assert(offsetof(TrailBehavior, DirectionX230) == (sizeof(void*) == 4 ? 0x230 : 0x2d4));
static_assert(offsetof(TrailBehavior, DirectionZ238) == (sizeof(void*) == 4 ? 0x238 : 0x2dc));
static_assert(offsetof(TrailBehavior, bMatchThrottle23c) == (sizeof(void*) == 4 ? 0x23c : 0x2e0));
static_assert(offsetof(TrailBehavior, Field240) == (sizeof(void*) == 4 ? 0x240 : 0x2e4));
static_assert(offsetof(TrailBehavior, CatchUpRange244) == (sizeof(void*) == 4 ? 0x244 : 0x2e8));
static_assert(sizeof(TrailBehavior) == (sizeof(void*) == 4 ? 0x248 : 0x2f0));
