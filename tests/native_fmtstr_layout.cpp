// Exercise the production libCommon FmtStr implementation on i686 using an
// independently specified mission-log byte image and a synthetic savegame
// subtree. Shared render layouts still block compiling this fixture on LP64.

#include "common_text.h"

#include <cmath>
#include <cstdio>
#include <cstring>

static int Failures = 0;

#define CHECK(cond)                                                          \
    do {                                                                     \
        if (!(cond)) {                                                       \
            ++Failures;                                                      \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);      \
        }                                                                    \
    } while (0)

// ---------------------------------------------------------------------------
// Layer 1: layout. Exact retail numbers; LP64 branch matches common_text.h.
// ---------------------------------------------------------------------------
#if __SIZEOF_POINTER__ == 4
enum : unsigned { kFmtSize = 0x18, kMadOff = 0x04, kIdxOff = 0x08,
                  kValSize = 0x0C, kValDataOff = 0x04, kValTagOff = 0x08, kValFlagsOff = 0x0A };
#else
enum : unsigned { kFmtSize = 0x20, kMadOff = 0x08, kIdxOff = 0x0C,
                  kValSize = 0x18, kValDataOff = 0x08, kValTagOff = 0x10, kValFlagsOff = 0x12 };
#endif

static_assert(sizeof(FmtStr) == kFmtSize, "fixture FmtStr size");
static_assert(sizeof(FmtStr::Val) == kValSize, "fixture Val size");
static_assert(sizeof(FmtStr::NavMarker) == 0x14, "fixture NavMarker size");
static_assert(__builtin_offsetof(FmtStr, Head) == 0x00, "fixture Head 0");
static_assert(__builtin_offsetof(FmtStr, MadLibId) == kMadOff, "fixture MadLibId");
static_assert(__builtin_offsetof(FmtStr, ValueIndex) == kIdxOff, "fixture ValueIndex");
static_assert(__builtin_offsetof(FmtStr::Val, Next) == 0x00, "fixture Val.Next 0 (tail-link cast)");
static_assert(__builtin_offsetof(FmtStr::Val, Value) == kValDataOff, "fixture Val payload slot");
static_assert(__builtin_offsetof(FmtStr::Val, Subtree) == kValDataOff, "union members share the slot");
static_assert(__builtin_offsetof(FmtStr::Val, TypeTag) == kValTagOff, "fixture Val.TypeTag");
static_assert(__builtin_offsetof(FmtStr::Val, Flags) == kValFlagsOff, "fixture Val.Flags");

static void CheckLayout()
{
    std::printf("pointer width      = %zu\n", sizeof(void*));
    std::printf("sizeof(FmtStr)     = %zu (expected 0x%X)\n", sizeof(FmtStr), kFmtSize);
    std::printf("sizeof(Val)        = %zu (expected 0x%X)\n", sizeof(FmtStr::Val), kValSize);
    std::printf("Val payload slot   = %zu (expected 0x%X)\n",
                __builtin_offsetof(FmtStr::Val, Value), kValDataOff);
    CHECK(sizeof(FmtStr) == kFmtSize);
    CHECK(sizeof(FmtStr::Val) == kValSize);
    CHECK(sizeof(FmtStr::NavMarker) == 0x14);
    CHECK(__builtin_offsetof(FmtStr::Val, Next) == 0x00);

    FmtStr F;
    CHECK(F.Head == nullptr && F.MadLibId == 0);
    for (int I = 0; I < FmtStr::KindCount; ++I)
        CHECK(F.ValueIndex[I] == 0);
}

// ---------------------------------------------------------------------------
// Layer 2: the deterministic wire image.
// ---------------------------------------------------------------------------
static void BuildCraft(FmtStr& S)
{
    S.begin_mad_lib(0x12345678u);
    S.append_string(0x0A0B0C0Du);
    S.append_int(0x44556677u);
    S.append_int(0x11121314u);            // same kind twice -> flags 0 then 1
    S.append_system(0x21u);
    S.append_base(0x22u);
    S.append_good(0x23u);
    S.append_rep_instance(-2);            // 0xFFFFFFFE
    S.append_rep_group(0x24u);
    S.append_zone_id(0x25u);
    S.append_spaceobj_id(0x26u);
    S.append_installation(0x27);
    S.append_loot(0x28);
    FmtStr::NavMarker M;
    M.Data[0] = 0x11110001u; M.Data[1] = 0x22220002u;
    M.Data[2] = 0x3F800000u; // 1.0f
    M.Data[3] = 0x40000000u; // 2.0f
    M.Data[4] = 0x40400000u; // 3.0f
    S.append_nav_marker(M);
    FmtStr T;
    T.begin_mad_lib(0x9ABCDEF0u);
    T.append_int(1u);
    T.append_string(2u);
    S.append_fmt_str(T);                  // nested 0x21, its own counter slot
}

// The exact flatten() output of BuildCraft, byte for byte (136 = 0x88 total).
static const unsigned char kWire[0x88] = {
    // {mad-lib id dword LE, node count word LE}
    0x78, 0x56, 0x34, 0x12,  0x0E, 0x00,
    // string id 0x0A0B0C0D ('s', flags 0)
    0x73, 0x00, 0x00,  0x0D, 0x0C, 0x0B, 0x0A,
    // int 0x44556677 ('d', flags 0)
    0x64, 0x00, 0x00,  0x77, 0x66, 0x55, 0x44,
    // int 0x11121314 ('d', flags 1 -- the per-kind counter stamp)
    0x64, 0x00, 0x01,  0x14, 0x13, 0x12, 0x11,
    // system/base/good
    0x53, 0x00, 0x00,  0x21, 0x00, 0x00, 0x00,
    0x42, 0x00, 0x00,  0x22, 0x00, 0x00, 0x00,
    0x47, 0x00, 0x00,  0x23, 0x00, 0x00, 0x00,
    // rep instance -2 (0xFFFFFFFE)
    0x52, 0x00, 0x00,  0xFE, 0xFF, 0xFF, 0xFF,
    // rep group / zone / spaceobj / installation / loot
    0x46, 0x00, 0x00,  0x24, 0x00, 0x00, 0x00,
    0x5A, 0x00, 0x00,  0x25, 0x00, 0x00, 0x00,
    0x4F, 0x00, 0x00,  0x26, 0x00, 0x00, 0x00,
    0x49, 0x00, 0x00,  0x27, 0x00, 0x00, 0x00,
    0x4C, 0x00, 0x00,  0x28, 0x00, 0x00, 0x00,
    // nav marker (0x4E): five payload dwords LE
    0x4E, 0x00, 0x00,
    0x01, 0x00, 0x11, 0x11,  0x02, 0x00, 0x22, 0x22,
    0x00, 0x00, 0x80, 0x3F,  0x00, 0x00, 0x00, 0x40,
    0x00, 0x00, 0x40, 0x40,
    // nested FmtStr (0x21): {sub mad-lib id LE, child count} + children
    0x21, 0x00, 0x00,
    0xF0, 0xDE, 0xBC, 0x9A,  0x02, 0x00,
    0x64, 0x00, 0x00,  0x01, 0x00, 0x00, 0x00,
    0x73, 0x00, 0x00,  0x02, 0x00, 0x00, 0x00,
};

static void CheckWire()
{
    FmtStr S;
    BuildCraft(S);

    unsigned char Buf[512];
    std::memset(Buf, 0, sizeof(Buf));
    int Written = S.flatten(Buf, sizeof(Buf));
    CHECK(Written == 0x88);
    if (Written != 0x88) { std::printf("FAIL flatten wrote %d\n", Written); return; }
    CHECK(std::memcmp(Buf, kWire, 0x88) == 0);
    if (std::memcmp(Buf, kWire, 0x88) != 0)
    {
        for (int I = 0; I < 0x88; ++I)
            if (Buf[I] != kWire[I]) { std::printf("first wire diff at %d: %02X vs %02X\n", I, Buf[I], kWire[I]); break; }
    }

    // Per-kind counters after construction.
    CHECK(S.ValueIndex[FmtStr::KindString] == 1);
    CHECK(S.ValueIndex[FmtStr::KindInt] == 2);
    CHECK(S.ValueIndex[FmtStr::KindSystem] == 1);
    CHECK(S.ValueIndex[FmtStr::KindBase] == 1);
    CHECK(S.ValueIndex[FmtStr::KindGood] == 1);
    CHECK(S.ValueIndex[FmtStr::KindUnused0D] == 0);
    CHECK(S.ValueIndex[FmtStr::KindRepInstance] == 1);
    CHECK(S.ValueIndex[FmtStr::KindRepGroup] == 1);
    CHECK(S.ValueIndex[FmtStr::KindZoneId] == 1);
    CHECK(S.ValueIndex[FmtStr::KindSpaceObjId] == 1);
    CHECK(S.ValueIndex[FmtStr::KindUnused13] == 1);   // append_fmt_str stamps +0x13
    CHECK(S.ValueIndex[FmtStr::KindInstallation] == 1);
    CHECK(S.ValueIndex[FmtStr::KindLoot] == 1);
    CHECK(S.ValueIndex[FmtStr::KindNavMarker] == 1);
    CHECK(S.MadLibId == 0x12345678u);

    // Node-level Val::flatten of the nested 0x21 node must match the same
    // slice of the FmtStr-level image (marshalbuffer.cpp uses this entry).
    FmtStr::Val* Node = S.Head;
    for (int I = 0; I < 13; ++I) Node = Node->Next;   // node14: the subtree
    CHECK(Node->TypeTag == 0x21);
    unsigned char NodeBuf[64];
    unsigned int Wrote = Node->flatten(NodeBuf, sizeof(NodeBuf));
    CHECK(Wrote == 0x17);   // 6 + 7 + 7 + 3 = 23
    CHECK(std::memcmp(NodeBuf, kWire + 6 + 12 * 7 + 0x17, 0x17) == 0);

    // get_flattened_size sums the NODE images; FmtStr::flatten adds its own
    // 6-byte {id, count} header on top (rpc_containers.cpp
    // RpcFlattenedFmtStrSize does the same 6 + sum).
    unsigned int Total = 0;
    for (const FmtStr::Val* V = S.Head; V != nullptr; V = V->Next)
        Total += V->get_flattened_size();
    CHECK(Total == Written - 6);
}

// ---------------------------------------------------------------------------
// Layer 3: unflatten round-trip.
// ---------------------------------------------------------------------------
static void CheckRoundTrip()
{
    FmtStr S;
    BuildCraft(S);
    unsigned char Buf[512];
    CHECK(S.flatten(Buf, sizeof(Buf)) == 0x88);

    FmtStr U;
    U.begin_mad_lib(0xFFFFFFFFu);           // dirty state
    U.append_int(1234u);
    U.append_string(5u);
    int Consumed = U.unflatten(Buf, 0);
    CHECK(Consumed == 0x88);
    CHECK(U.MadLibId == 0x12345678u);
    for (int I = 0; I < FmtStr::KindCount; ++I)
        CHECK(U.ValueIndex[I] == 0);        // the wire never carries counters
    CHECK(U == S);

    unsigned char Buf2[512];
    CHECK(U.flatten(Buf2, sizeof(Buf2)) == 0x88);
    CHECK(std::memcmp(Buf2, kWire, 0x88) == 0);   // stable re-serialization

    // unflatten(nullptr): full clear, returns 0 (documented retail quirk).
    U.unflatten(nullptr, 0);
    CHECK(U.Head == nullptr && U.MadLibId == 0);
    for (int I = 0; I < FmtStr::KindCount; ++I)
        CHECK(U.ValueIndex[I] == 0);
}

// ---------------------------------------------------------------------------
// Layer 4: ownership and comparison semantics.
// ---------------------------------------------------------------------------
static FmtStr::Val* FindTag(FmtStr& S, unsigned short Tag, unsigned Skip = 0)
{
    for (FmtStr::Val* V = S.Head; V != nullptr; V = V->Next)
        if (V->TypeTag == Tag)
        {
            if (Skip-- == 0) return V;
        }
    return nullptr;
}

static void CheckOwnership()
{
    FmtStr S;
    BuildCraft(S);

    // operator= deep copy: mutating S must not touch the copy.
    FmtStr A;
    A = S;
    CHECK(A == S);
    S.append_int(0xF0F0F0F0u);
    CHECK(!(A == S));
    unsigned char Buf[512];
    CHECK(A.flatten(Buf, sizeof(Buf)) == 0x88);
    CHECK(std::memcmp(Buf, kWire, 0x88) == 0);   // the copy is the original image

    // Nav block deep copy: poke one copy's payload, the other stays equal
    // to the pristine wire (operator== uses epsilon for dwords[2..4]).
    FmtStr P, Q;
    BuildCraft(P);
    Q = P;
    FmtStr::Val* PN = FindTag(P, 0x4E), *QN = FindTag(Q, 0x4E);
    CHECK(PN != nullptr && QN != nullptr);
    CHECK(PN->Marker != QN->Marker);              // deep: distinct blocks
    CHECK(std::memcmp(PN->Marker, QN->Marker, sizeof(FmtStr::NavMarker)) == 0);
    QN->Marker->Data[2] = 0x3F80CCCCu;            // 1.005f: |diff| <= 0.1 -> still equal
    CHECK(P == Q);
    QN->Marker->Data[2] = 0x3FC00000u;            // 1.5f: |diff| > 0.1  -> unequal
    CHECK(!(P == Q));
    QN->Marker->Data[2] = 0x3F800000u;            // restored; dwords[0..1] exact compare
    QN->Marker->Data[0] += 1;
    CHECK(!(P == Q));

    // NaN component is unequal too (the FPU compare leaves JP -> false).
    FmtStr R;
    R = P;
    FmtStr::Val* RN = FindTag(R, 0x4E);
    RN->Marker->Data[4] = 0x7FC00000u;
    CHECK(!(P == R));

    // operator== checks MadLibId FIRST: identical lists, different ids.
    FmtStr X, Y;
    X.begin_mad_lib(1); X.append_int(2u);
    Y.begin_mad_lib(2); Y.append_int(2u);
    CHECK(!(X == Y));
    FmtStr X2;
    X2.begin_mad_lib(1); X2.append_int(2u);
    CHECK(X == X2);

    // destroy() frees the chain but leaves MadLibId and counters.
    unsigned char SavedIdx[FmtStr::KindCount];
    std::memcpy(SavedIdx, X.ValueIndex, FmtStr::KindCount);
    X.destroy();
    CHECK(X.Head == nullptr);
    CHECK(X.MadLibId == 1u);
    CHECK(std::memcmp(X.ValueIndex, SavedIdx, FmtStr::KindCount) == 0);

    // (MadLibId, chain) ctor deep-copies; the source may die.
    FmtStr S2;
    BuildCraft(S2);
    FmtStr C(0x12345678u, S2.Head);
    S2.destroy();                                  // chain gone; C keeps copies
    unsigned char Buf3[512];
    CHECK(C.flatten(Buf3, sizeof(Buf3)) == 0x88);  // same wire without the ctor counters
    CHECK(std::memcmp(Buf3, kWire, 0x88) == 0);
    CHECK(C.ValueIndex[FmtStr::KindString] == 0);  // ctor never stamps counters

    // append_void: rebuild a node from a serialized Val.
    FmtStr::Val V(0x64, reinterpret_cast<void*>(static_cast<uintptr_t>(0xDEADBEEFu)), 3);
    unsigned char VB[16];
    CHECK(V.flatten(VB, sizeof(VB)) == 7);
    CHECK(VB[0] == 0x64 && VB[1] == 0x00 && VB[2] == 0x03);
    CHECK(VB[3] == 0xEF && VB[4] == 0xBE && VB[5] == 0xAD && VB[6] == 0xDE);
    FmtStr W;
    CHECK(W.append_void(VB) == 7);
    CHECK(W.Head != nullptr && W.Head->Next == nullptr);
    CHECK(W.Head->TypeTag == 0x64 && W.Head->Flags == 3 && W.Head->Value == 0xDEADBEEFu);
    CHECK(W.ValueIndex[FmtStr::KindInt] == 0);     // append_void never stamps
}

// ---------------------------------------------------------------------------
// Layer 4b: the mission-log pack/append/extract helpers.
// ---------------------------------------------------------------------------
static void CheckMissionLog()
{
    FmtStr S;
    BuildCraft(S);

    unsigned char Buf[1024];
    std::memset(Buf, 0xAA, sizeof(Buf));
    int N = PackMissionLogData(0, &S, Buf, sizeof(Buf));
    CHECK(N == 8);
    CHECK(*(int*)Buf == 0 && *(int*)(Buf + 4) == 0);

    N = PackMissionLogData(1, &S, Buf, sizeof(Buf));
    CHECK(N == 8 + 0x88);
    CHECK(*(int*)Buf == 1 && *(int*)(Buf + 4) == 1);
    CHECK(std::memcmp(Buf + 8, kWire, 0x88) == 0);

    N = PackMissionLogData(2, &S, Buf, sizeof(Buf));
    CHECK(N == 8);

    unsigned char* Cursor = Buf;
    int Offset = 0;
    AppendMissionLogData(&S, Cursor, Offset, 256);
    CHECK(Offset == 0x88 && Cursor == Buf + 0x88);
    CHECK(std::memcmp(Buf, kWire, 0x88) == 0);

    Cursor = Buf;
    int Remaining = 256;
    FmtStr Back;
    ExtractMissionLogData(&Back, Cursor, Remaining);
    CHECK(Remaining == 256 - 0x88 && Cursor == Buf + 0x88);
    CHECK(Back == S);
}

// ---------------------------------------------------------------------------
// Layer 5: the savegame tag-0x21 pattern (the LP64 full-width-slot consumer).
// ---------------------------------------------------------------------------
static void CheckSavegamePattern()
{
    // src/Server/server_savegame.cpp:188 exactly: build a Val whose data
    // argument is a REAL heap pointer (tag 0x21) through the
    // (tag, data, flags) ctor, hand it to FmtStr::append, then let the
    // FmtStr destructor free it through the union (ASan-checked).
    FmtStr* Sub = new FmtStr();
    Sub->begin_mad_lib(0x0BADF00Du);
    Sub->append_int(7u);

    FmtStr G;
    FmtStr::Val* N = new FmtStr::Val(static_cast<unsigned short>(0x21),
                                     static_cast<void*>(Sub), 5);
    CHECK((void*)N->Subtree == (void*)Sub);        // full-width round trip
    G.append(N);
    CHECK(G.Head == N && N->Next == nullptr);

    unsigned char Buf[64];
    int W = G.flatten(Buf, sizeof(Buf));
    CHECK(W == 6 + 3 + 4 + 2 + 7);
    const unsigned char Exp[] = {
        0x00, 0x00, 0x00, 0x00, 0x01, 0x00,          // mad-lib 0, one node
        0x21, 0x00, 0x05,                             // 0x21, flags 5 (from the ctor)
        0x0D, 0xF0, 0xAD, 0x0B, 0x01, 0x00,           // nested id + child count
        0x64, 0x00, 0x00, 0x07, 0x00, 0x00, 0x00,
    };
    CHECK(std::memcmp(Buf, Exp, sizeof(Exp)) == 0);

    // Equality reaches through the union: compare G with an equivalent tree.
    FmtStr H;
    H.begin_mad_lib(0u);
    FmtStr T2;
    T2.begin_mad_lib(0x0BADF00Du);
    T2.append_int(7u);
    H.append_fmt_str(T2);
    CHECK(G == H);

    // ~FmtStr walks: ~Val(tag 0x21) frees the children, then `delete
    // Subtree` through the union slot -- the pointer stored via the ctor
    // must be the one freed (ASan verifies exactly).
    G.destroy();                                    // frees Sub too
    CHECK(G.Head == nullptr);
    // H/T2 die at scope exit.
}

int main()
{
    std::printf("native_fmtstr_layout: pointer width %zu\n", sizeof(void*));
    CheckLayout();
    CheckWire();
    CheckRoundTrip();
    CheckOwnership();
    CheckMissionLog();
    CheckSavegamePattern();
    if (Failures != 0)
    {
        std::printf("RESULT: %d FAILURE(S)\n", Failures);
        return 1;
    }
    std::printf("RESULT: PASS\n");
    return 0;
}
