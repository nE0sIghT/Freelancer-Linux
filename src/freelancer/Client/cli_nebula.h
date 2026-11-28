// Freelancer Decomp: a reimplementation of the Freelancer (2003) game client and engine,
// faithful to the behaviour of the original game.
// This file was reconstructed by reverse engineering the binaries of Freelancer 1.1,
// developed by Digital Anvil.
// Author: Giperion.

#pragma once

// Retail Client/Space/JumpEffect.cpp — Nebula renderable (operator_new 0x2d0).
// See docs/re/freelancer.md (Space section).
//
// Layout notes (trees):
//   +0x04  VC6 tree nodes 0x5c (FUN_00509c30) — root@+0x08, head@+0x0c, count@+0x14
//   +0x38  zone_shell map (FUN_004e7f60, VC6 nodes 0x18) — a real std::map in the port
//   +0x270 GameLight* ambient (FUN_00537a90), driven by FUN_005097c0
//
#include "common_net.h"
#include "common_universe.h"
#include "texture_shapes.h"

#include <cstddef>
#include <map>

struct FSpaceCamera;

// FUN_00550180 — Clouds subobject (SpaceTerrainRenderComp), sizeof 0x12c.
// Also allocated by TexturePanels::Load for nested [Clouds] / Exterior panels.
struct FNebulaClouds
{
    FNebulaClouds();
    ~FNebulaClouds();
    FNebulaClouds(FNebulaClouds const&) = delete;
    FNebulaClouds& operator=(FNebulaClouds const&) = delete;

    unsigned char** Puffs;
    int RequestedPuffCount;
    float CountDetail;
    int PuffCount;
    int VisibilityBudget;
    int ActivePuffCount;
    FTexShape* LightningShapes[4];
    FTexShape* PuffShapes[8];
    float PuffWeights[8];
    int ShapeCount;
    float PanelNormal[3];
    Vector PuffColors[2];
    float LightningColor[3];
    float LightningGap;
    float LightningDuration;
    float LightningSize;
    float PuffRadius;
    float RadiusDetail;
    float PuffDrift;
    float MaxAlpha;
    float CameraOffset;
    float NearFadeReach;
    float MaxDistance;
    Universe::IZoneImmersion const* Owner;
    float LocalLightRange;
    float LocalLightColor[3];
    unsigned UnusedD8;
    float LightningIntensity;
    float VisibilityFade;
    float NearFadeStart;
    float NearFadeEnd;
    unsigned char HasPuffs;
    unsigned char PadED[3];
    unsigned UnusedF0;
    float Center[3];
    float SpawnRadius;
    float FullVisibility;
    float BudgetVisibility;
    float UnrestrictedVisibility;
    int NoCloudBlend;
    int ZWriteClouds;
    int DisableClouds;
    int DisableWisps;
    int DisableLightningBolts;
    int DisableLightningFlash;
    int DisableBatcher;
};

static_assert(sizeof(FNebulaClouds) == (sizeof(void*) == 4 ? 0x12c : 0x170));
static_assert(offsetof(FNebulaClouds, LightningShapes) == (sizeof(void*) == 4 ? 0x18 : 0x20));
static_assert(offsetof(FNebulaClouds, PuffShapes) == (sizeof(void*) == 4 ? 0x28 : 0x40));
static_assert(offsetof(FNebulaClouds, PuffWeights) == (sizeof(void*) == 4 ? 0x48 : 0x80));
static_assert(offsetof(FNebulaClouds, Owner) == (sizeof(void*) == 4 ? 0xc4 : 0x100));
static_assert(offsetof(FNebulaClouds, HasPuffs) == (sizeof(void*) == 4 ? 0xec : 0x12c));

// DAT_00679860 -- SpaceTerrainRenderComp.cpp's lazily filled I3DMathEngine (FUN_005b73e0 on
// first use). Readers: FUN_0054c8b0 (0x0054cb06, the band rings in cli_asteroid.cpp),
// FUN_00550d40 (0x00550e2f, 0x0055123e) and FUN_00551500 (0x0055156e, 0x005519f3, 0x00551b94).
struct I3DMathEngine;
extern I3DMathEngine* G_CloudsMath;

void NebulaCloudsParseIni(FNebulaClouds* Clouds, class INI_Reader& Reader,
                          FShapeDB* Shapes); // FUN_00550240
void NebulaCloudsRebuildBits(FNebulaClouds* Clouds);               // FUN_00550b60 (+ FUN_00550040)
void NebulaCloudsApplyDetail(FNebulaClouds* Clouds, float Detail); // FUN_005524a0
void NebulaCloudsRegenExcluded(FNebulaClouds* Clouds, void* ExclusionCtx); // FUN_005513b0
// FUN_00550d40 (__thiscall, RET 0x10) — per-frame puff update: fade, cull, sort, respawn,
// drift, move; active count at +0x14. Camera is an ICamera (vt+0x0c / vt+0x10).
void NebulaCloudsUpdate(FNebulaClouds* Clouds, void* Camera, float Dt, float Visibility,
                        Exclusion::NebulaExclusionZoneMgr* ExclusionMgr);

struct FNebulaCloudsListNode
{
    FNebulaCloudsListNode* Next;
    FNebulaCloudsListNode* Prev;
    FNebulaClouds* Clouds;
};

struct FNebulaZoneShell;
typedef std::map<unsigned, FNebulaZoneShell*> FNebulaZoneShellMap;

struct FNebulaEffectCompanion
{
    FNebulaEffectCompanion();
    ~FNebulaEffectCompanion();
    void* Values[4];
};

struct FNebulaCloudsListStorage
{
    FNebulaCloudsListStorage();
    ~FNebulaCloudsListStorage();
    unsigned Allocator; // Intentionally unwritten, as in the existing list constructor.
    FNebulaCloudsListNode* Sentinel;
    unsigned Count;
};
static_assert(sizeof(FNebulaEffectCompanion) == (sizeof(void*) == 4 ? 0x10 : 0x20),
              "Nebula companion size");
static_assert(sizeof(FNebulaCloudsListStorage) == (sizeof(void*) == 4 ? 0xc : 0x18),
              "Nebula clouds list size");
static_assert(offsetof(FNebulaCloudsListStorage, Sentinel) == (sizeof(void*) == 4 ? 0x4 : 0x8),
              "clouds list Sentinel");
static_assert(offsetof(FNebulaCloudsListStorage, Count) == (sizeof(void*) == 4 ? 0x8 : 0x10),
              "clouds list Count");
static_assert(sizeof(FShapeDB) < 0x18, "ShapeDB fits reserved storage");
#ifdef __linux__
static_assert(sizeof(FOwningSlot<FNebulaZoneShellMap>) < 0x14,
              "the owned zone-shell slot keeps positive padding in the 0x14 bytes");
#else
static_assert(sizeof(FNebulaZoneShellMap) < 0x14, "zone shell map fits reserved storage");
#endif

// Runtime records for the exterior bolts. The i686 offsets match retail.
struct FGameLight;

struct FNebulaBoltSegment
{
    // Retail segment record, 0x20 bytes on i686: +0x00 position relative to the zone,
    // +0x0c radius, +0x10 the shape (a raw pointer stored as a float dword at retail),
    // +0x14 bolt axis. LP64 grows the pointer slot (measured).
    float Pos[3];        // retail +0x00
    float Radius;        // retail +0x0c
    FTexShape* Shape;    // retail +0x10
    float Axis[3];       // retail +0x14
};

struct FNebulaBoltState
{
    unsigned char ReloadFlag;      // +0x00 retail +0x4c: set by Load, cleared in Update
    unsigned char Pad01[3];
    float SortTimer;               // +0x04 retail +0x50
    float BoltSortTimer;           // +0x08 retail +0x54
    float OrientTimer;             // +0x0c retail +0x58
    FTexShape* FillShape;          // +0x10 retail +0x5c
    FTexShape* Shapes[8];          // +0x14 retail +0x60
    float ShapeWeights[8];         // +0x34 retail +0x80
    int ShapeCount;                // +0x54 retail +0xa0
    float BitRadius;               // +0x58 retail +0xa4
    float Color[3];                // +0x5c retail +0xa8
    float Opacity;                 // +0x68 retail +0xb4 (INI "opacity"; the draw reads +0xb8)
    float DrawOpacity;             // +0x6c retail +0xb8
    int PlaneSlices;               // +0x70 retail +0xbc
    int MinBits;                   // +0x74 retail +0xc0
    int MaxBits;                   // +0x78 retail +0xc4
    float BitRadiusLo;             // +0x7c retail +0xc8
    float BitRadiusHi;             // +0x80 retail +0xcc
    float EquatorFactor;           // +0x84 retail +0xd0
    float MoveBitPercent;          // +0x88 retail +0xd4
    int EdgeFadeMode;              // +0x8c retail +0xd8
    int SegCount;                  // +0x90 retail +0xdc
    FNebulaBoltSegment* SegBuffer; // +0x94 retail +0xe0
};

// FNebulaEffect +0x100 (i686): the [Lightning] record (FUN_00552570 loads it as a float
// array), the zone pointer the [Lightning] parse stores right after it (blob+0x148), and
// the [BackgroundLightning]/[DynamicLightning] state (FUN_00504e60 parse, FUN_005094b0
// gate, FUN_005097c0 ambient tick). The record
// carries three pointer slot kinds (texture reference at float index 0xe, the UV block
// pointer of each bolt at +0x18, the zone copy at +0x148), which widen at LP64 instead of
// truncating; the i686 byte map is pinned by the asserts.
struct FNebulaLightningBolt
{
    // Retail 0x1c-byte lightning segment (FUN_005526f0): camera-facing quad endpoints and
    // the UV block pointer of the [Lightning] texture.
    float A[3];   // retail segment +0x00
    float B[3];   // retail segment +0x0c
    float* Uv;    // retail segment +0x18 (a float pointer slot at retail)
};

struct FNebulaLightningState
{
    // Retail Lightning[0x00..0x0d] as indexed floats: countdown [0], intensity [5],
    // color [7..9], gap [10], duration [11], [12]. Slots the port never touches stay
    // raw-indexed (FUN_00552570 reads them by float index).
    float Slots[0xe];          // region +0x00 (object +0x100)
    FTextureRef* TexRef;       // region +0x38 (object +0x138) == Lightning[0xe]
    float Unused3C[3];         // region +0x3c (object +0x13c) == Lightning[0xf..0x11];
                               // LoadIni only zeroes them
    FNebulaLightningBolt Bolts[8]; // region +0x48 (object +0x148 i686): the eight segments
    int BoltCounters[8];       // region +0x128 (object +0x228 i686): FUN_005529b0 counter slots
    Universe::IZone* ZoneCopy; // region +0x148 (object +0x248): Lightning[0x52]'s word
                               // stores the zone
    unsigned char Flag;        // region +0x14c (object +0x24c): lightning active flag
                               // (FUN_00552570 / FUN_00552xxx); ctor store B[0x24c] = 0
    unsigned char Pad14D[3];   // region +0x14d..0x14f
    float BgGap;               // region +0x150 (object +0x250)
    float BgDuration;              // retail +0x254
    float BgAccum;                 // retail +0x258 (init -gap)
    float BgColor[3];              // retail +0x25c
    float BgIntensity;             // retail +0x268
    unsigned char BgActive;        // retail +0x26c
    unsigned char Pad26D[3];
    FGameLight* DynLight;          // retail +0x270
    float DynGap;                  // retail +0x274
    float DynDuration;             // retail +0x278
    float DynAccum;                // retail +0x27c
    float DynColor[3];             // retail +0x280
    float DynAmbientIntensity;     // retail +0x28c
    float DynIntensityIncrease;    // retail +0x290
    float Fade;                    // retail +0x294: 0..1 progression into the nebula
};

// FNebulaEffect +0x2a0 (i686): the [Fog] color and the computed fog range (FUN_00504e60
// parse, Update's near/far blend, FUN_00509714 floor, fog-state draw).
struct FNebulaFogState
{
    float Color[3];      // +0x00 retail +0x2a0
    float NearCalc;      // +0x0c retail +0x2ac (INebula GetFloat2AC)
    float FarCalc;       // +0x10 retail +0x2b0 (INebula GetFloat2B0)
    float MaxCloudsReach;// +0x14 retail +0x2b4
    unsigned char Flag2B8; // +0x18 retail +0x2b8
    unsigned char Pad2B9[3];
    float FarFloor;      // +0x1c retail +0x2bc
};

// FNebulaEffect +0x2c0 (i686): load flag and [NebulaLight] state.
struct FNebulaTailState
{
    unsigned char Loaded;
    unsigned char Pad2C1[3];           // retail +0x2c1..0x2c3
    float SunBurnthroughIntensity;     // retail +0x2c4
    float SunBurnthroughScaler;        // retail +0x2c8
    unsigned char AmbientSet;          // retail +0x2cc
    unsigned char AmbientBytes[3];     // retail +0x2cd..0x2cf (INebula GetAmbientBytes)
};

struct INebula
{
    virtual void Load(char const* FilePath, char const* ZoneName) = 0;
    virtual void Shutdown() = 0;
    virtual void Update(FSpaceCamera* Camera, float Dt) = 0;
    virtual void DrawFogOverlay(void* Camera) = 0;
    virtual void DrawFogShell(void* Camera) = 0;
    virtual void DrawBoltsPass(void* Camera) = 0;
    virtual void DrawExclusionShell(void* Camera) = 0;
    virtual void DrawCloudsPanels(FSpaceCamera* Camera) = 0;
    virtual float ZoneExteriorFactor(float const* CamPos3) = 0;
    virtual float GetFloat294() = 0;
    virtual float GetFloat2C4() = 0;
    virtual float GetFloat2C8() = 0;
    virtual float* CopyFogRgb(float* OutRgb3) = 0;
    virtual float* FillFogRgb(float* OutRgb3) = 0;
    virtual float GetFloat2AC() = 0;
    virtual float FogFactor(float const* CamPos3) = 0;
    virtual float GetFloat2B0() = 0;
    virtual float FogFarClamp(float Unused) = 0;
    virtual unsigned char const* GetAmbientBytes() = 0;
    virtual Universe::IZone* GetZone() = 0;
    virtual float GetZoneCenterRadius(float* OutPos3) = 0;
    virtual void Detail(float DetailLevel) = 0;
    virtual ~INebula() {}
};

struct FNebulaEffect : INebula
{
    FNebulaEffect();
    void Load(char const* FilePath, char const* ZoneName) override;
    void Shutdown() override;
    void Update(FSpaceCamera* Camera, float Dt) override;
    void DrawFogOverlay(void* Camera) override;
    void DrawFogShell(void* Camera) override;
    void DrawBoltsPass(void* Camera) override;
    void DrawExclusionShell(void* Camera) override;
    void DrawCloudsPanels(FSpaceCamera* Camera) override;
    float ZoneExteriorFactor(float const* CamPos3) override;
    float GetFloat294() override;
    float GetFloat2C4() override;
    float GetFloat2C8() override;
    float* CopyFogRgb(float* OutRgb3) override;
    float* FillFogRgb(float* OutRgb3) override;
    float GetFloat2AC() override;
    float FogFactor(float const* CamPos3) override;
    float GetFloat2B0() override;
    float FogFarClamp(float Unused) override;
    unsigned char const* GetAmbientBytes() override;
    Universe::IZone* GetZone() override;
    float GetZoneCenterRadius(float* OutPos3) override;
    void Detail(float DetailLevel) override;
    ~FNebulaEffect() override;

    FShapeDB Shapes;                                 // +0x04
    unsigned char ShapePadding[0x18 - sizeof(FShapeDB)];
    float FrameDelta;                                // +0x1c
    Universe::IZone* Zone;                            // +0x20
    Exclusion::NebulaExclusionZone* CurrentExclZone;   // +0x24 (was unsigned Field24)
    float CurrentExclImmersion;                       // +0x28 (was unsigned Field28)
    unsigned char Flag2C;                            // +0x2c
    unsigned char Pad2D[3];
    FNebulaZoneShell* CurrentExclShell;              // +0x30 (was unsigned Field30)
    Exclusion::NebulaExclusionZoneMgr* ExclusionMgr;  // +0x34
    FOwningSlot<FNebulaZoneShellMap> ZoneShells;     // +0x38
    unsigned char MapPadding[0x14 - sizeof(FOwningSlot<FNebulaZoneShellMap>)];
    FNebulaBoltState Bolts;                          // +0x4c
    FNebulaEffectCompanion Companion;                // +0xe4
    FNebulaCloudsListStorage Clouds;                  // +0xf4
    FNebulaLightningState Lightning;                  // +0x100
    float FogDistance;                                // +0x298
    float FogNear;                                    // +0x29c
    FNebulaFogState Fog;                              // +0x2a0
    FNebulaTailState Tail;                            // +0x2c0
};

// Keep retail offsets on i686 and native member alignment on amd64.
static_assert(sizeof(FNebulaEffect) == (sizeof(void*) == 4 ? 0x2d0 : 0x368), "Nebula 0x2d0");
static_assert(offsetof(FNebulaEffect, Shapes) == (sizeof(void*) == 4 ? 0x04 : 0x8), "Shapes");
static_assert(offsetof(FNebulaEffect, FrameDelta) == (sizeof(void*) == 4 ? 0x1c : 0x20),
              "FrameDelta");
static_assert(offsetof(FNebulaEffect, Zone) == (sizeof(void*) == 4 ? 0x20 : 0x28), "Zone");
static_assert(offsetof(FNebulaEffect, CurrentExclZone) == (sizeof(void*) == 4 ? 0x24 : 0x30),
              "excl zone");
static_assert(offsetof(FNebulaEffect, CurrentExclImmersion) ==
              (sizeof(void*) == 4 ? 0x28 : 0x38), "excl immersion");
static_assert(offsetof(FNebulaEffect, CurrentExclShell) == (sizeof(void*) == 4 ? 0x30 : 0x40),
              "excl shell");
static_assert(offsetof(FNebulaEffect, ExclusionMgr) == (sizeof(void*) == 4 ? 0x34 : 0x48),
              "ExclusionMgr");
static_assert(offsetof(FNebulaEffect, ZoneShells) == (sizeof(void*) == 4 ? 0x38 : 0x50),
              "zone shell map");
static_assert(offsetof(FNebulaEffect, Bolts) == (sizeof(void*) == 4 ? 0x4c : 0x68),
              "bolt state");
static_assert(offsetof(FNebulaEffect, Companion) == (sizeof(void*) == 4 ? 0xe4 : 0x128),
              "Companion");
static_assert(offsetof(FNebulaEffect, Clouds) == (sizeof(void*) == 4 ? 0xf4 : 0x148),
              "Clouds list");
static_assert(offsetof(FNebulaEffect, Lightning) == (sizeof(void*) == 4 ? 0x100 : 0x160),
              "lightning state");
static_assert(offsetof(FNebulaEffect, FogDistance) == (sizeof(void*) == 4 ? 0x298 : 0x330),
              "FogDistance");
static_assert(offsetof(FNebulaEffect, Tail) == (sizeof(void*) == 4 ? 0x2c0 : 0x358),
              "Tail");

static_assert(sizeof(FNebulaBoltSegment) == (sizeof(void*) == 4 ? 0x20 : 0x28),
              "bolt segment 0x20");
static_assert(offsetof(FNebulaBoltSegment, Shape) == 0x10, "bolt segment Shape (both)");
static_assert(sizeof(FNebulaBoltState) == (sizeof(void*) == 4 ? 0x98 : 0xc0),
              "bolt state 0x98");
static_assert(offsetof(FNebulaBoltState, FillShape) == 0x10,
              "bolt FillShape");
static_assert(offsetof(FNebulaBoltState, Shapes) == (sizeof(void*) == 4 ? 0x14 : 0x18),
              "bolt Shapes[8]");
static_assert(offsetof(FNebulaBoltState, ShapeWeights) == (sizeof(void*) == 4 ? 0x34 : 0x58),
              "bolt ShapeWeights");
static_assert(offsetof(FNebulaBoltState, SegBuffer) == (sizeof(void*) == 4 ? 0x94 : 0xb8),
              "bolt SegBuffer");
// The lightning record carries the texture slot, eight bolt records (each with its UV
// pointer), the counter block, the zone and the ambient light.
static_assert(sizeof(FNebulaLightningBolt) == (sizeof(void*) == 4 ? 0x1c : 0x20),
              "lightning bolt 0x1c");
static_assert(offsetof(FNebulaLightningBolt, Uv) == 0x18, "lightning bolt Uv (both)");
static_assert(sizeof(FNebulaLightningState) == (sizeof(void*) == 4 ? 0x198 : 0x1d0),
              "lightning state 0x198");
static_assert(offsetof(FNebulaLightningState, TexRef) == 0x38, "lightning TexRef (both)");
static_assert(offsetof(FNebulaLightningState, Bolts) == (sizeof(void*) == 4 ? 0x48 : 0x50),
              "lightning bolts");
static_assert(offsetof(FNebulaLightningState, BoltCounters) ==
              (sizeof(void*) == 4 ? 0x128 : 0x150), "lightning bolt counters");
static_assert(offsetof(FNebulaLightningState, ZoneCopy) ==
              (sizeof(void*) == 4 ? 0x148 : 0x170), "lightning zone");
static_assert(offsetof(FNebulaLightningState, BgGap) == (sizeof(void*) == 4 ? 0x150 : 0x17c),
              "lightning BgGap");
static_assert(offsetof(FNebulaLightningState, DynLight) == (sizeof(void*) == 4 ? 0x170 : 0x1a0),
              "lightning DynLight");
static_assert(offsetof(FNebulaLightningState, Fade) == (sizeof(void*) == 4 ? 0x194 : 0x1c8),
              "lightning Fade");
static_assert(sizeof(FNebulaFogState) == 0x20, "fog state width-invariant 0x20");
static_assert(offsetof(FNebulaFogState, FarFloor) == 0x1c, "fog FarFloor");
static_assert(sizeof(FNebulaTailState) == 0x10, "nebula tail size");
static_assert(offsetof(FNebulaTailState, SunBurnthroughIntensity) == 4, "tail +4 (retail +0x2c4)");
static_assert(offsetof(FNebulaTailState, AmbientBytes) == 0xd, "tail AmbientBytes");

FNebulaEffect* NebulaConstruct(FNebulaEffect* This);
FNebulaEffect* NebulaCreate();
void NebulaDestroy(FNebulaEffect* Nebula);

// LAB_00509ac0
void NebulaSetDetail(FNebulaEffect* Nebula, float Detail);

// FUN_00506600
void NebulaRebuild(FNebulaEffect* Nebula);

// FUN_00506cc0
void NebulaShutdown(FNebulaEffect* Nebula);

// LAB_00506f20 — vtable +0x08 (RET 8). Arg1 = camera ([ESP+0x3c] after the prologue, its
// vt+0xc gives the position); arg2 = frame dt, stored to +0x1c (506f20 MOV EAX,[ESP+8]).
// Caller: StarSysUpdate FUN_00554eb0 (PUSH dt; PUSH cam; CALL [EDX+8]).
void NebulaUpdate(FNebulaEffect* Nebula, FSpaceCamera* Camera, float Dt);

// FUN_00507340 — bolt segment basis re-orient
void NebulaOrientBolts(FNebulaEffect* Nebula, float Tx, float Ty, float Tz);

// FUN_005074e0 — exclusion-shell fog frustum draw (+0x5c FTexShape*)
void NebulaUpdateBoltCamera(FNebulaEffect* Nebula, float CamX, float CamY, float CamZ);

// FUN_00507ed0 — bolt draw (Win3D quads + Pipeline RS 0x18)
void NebulaDrawBolts(FNebulaEffect* Nebula, void* Camera);

// FUN_00504cf0 — full object destructor body
void NebulaDestruct(FNebulaEffect* Nebula);

// FUN_00509b80 — PerfOptions "Nebula" apply: set global detail, walk StarSys list.
void NebulaApplyGlobalDetail(float Detail);

// FUN_00422440 (cdecl) — fog colour from float RGB (x255, clamped) and the raw float bits of
// FogStart / FogEnd into D3DRS 0x22 / 0x24 / 0x25, fog modes by pipeline state 0xd, FOGENABLE.
void FogApplyColorAndRange(float const* Rgb3, float FogStart, float FogEnd);
