// FSpatialEntry layout + spatial-partition behavior fixture for amd64 LP64
// bring-up and i686 regression coverage.
//
// Layer 1 (always built, both architectures): exact per-pointer-width layout
// of FSpatialEntry -- compile-time pins mirror the production static_asserts
// and runtime checks re-derive the same numbers from the actual type, so a
// silent compiler/layout drift fails here independently of the header.
//
// Layer 2 (always built, both architectures): synthetic host-behavior proof
// over the pinned record itself: the leaf-bucket "first null Object" walk the
// production BSP nodes use (FSpatialNode::CountUsed/AddEntry), replayed over
// a local 8-slot array of FSpatialEntry, proves pointer-sized Object values
// round-trip inside the LP64 record including empty-slot detection. Clearly
// labeled synthetic: it exercises the LAYOUT, not the production algorithm.
//
// Layer 3 (FL_SPATIAL_BEHAVIOR): behavior of the
// production Common implementation -- NewSpatial("BSP"/"Linear"), Add,
// AddArray, QuerySphere, Remove, Clear, AppendResult capacity semantics --
// against brute-force ground-truth hit sets with exact set equality.
//
// All synthetic data; no game DATA, no gameplay. Coordinates are dyadic
// (exact IEEE-754) so the strict Reach*Reach > DistSq boundary is exact.

#include "common_spatial.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>

static int Failures = 0;

#define CHECK(cond)                                                        \
    do {                                                                   \
        if (!(cond)) {                                                     \
            ++Failures;                                                    \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);    \
        }                                                                  \
    } while (0)

// ---------------------------------------------------------------------------
// Layer 1: exact layout, compile-time mirror + runtime re-derivation.
// ---------------------------------------------------------------------------

#if __SIZEOF_POINTER__ == 4
enum : unsigned { kExpectedEntrySize = 0x14, kExpectedPositionOffset = 0x04,
                  kExpectedRadiusOffset = 0x10 };
#else
enum : unsigned { kExpectedEntrySize = 0x18, kExpectedPositionOffset = 0x08,
                  kExpectedRadiusOffset = 0x14 };
#endif

// Independent compile-time pins (do NOT rely on the header asserts being on).
static_assert(sizeof(FSpatialEntry) == kExpectedEntrySize, "fixture entry size");
static_assert(__builtin_offsetof(FSpatialEntry, Object) == 0x00, "fixture Object");
static_assert(__builtin_offsetof(FSpatialEntry, Position) == kExpectedPositionOffset, "fixture Position");
static_assert(__builtin_offsetof(FSpatialEntry, Radius) == kExpectedRadiusOffset, "fixture Radius");

static void CheckLayout()
{
    std::printf("sizeof(void*)      = %zu\n", sizeof(void*));
    std::printf("FSpatialEntry size = %zu (expected 0x%X)\n", sizeof(FSpatialEntry), kExpectedEntrySize);
    std::printf("Object   offset    = %zu (expected 0x00)\n", __builtin_offsetof(FSpatialEntry, Object));
    std::printf("Position offset    = %zu (expected 0x%X)\n",
                __builtin_offsetof(FSpatialEntry, Position), kExpectedPositionOffset);
    std::printf("Radius   offset    = %zu (expected 0x%X)\n",
                __builtin_offsetof(FSpatialEntry, Radius), kExpectedRadiusOffset);
    CHECK(sizeof(FSpatialEntry) == kExpectedEntrySize);
    CHECK(__builtin_offsetof(FSpatialEntry, Object) == 0x00);
    CHECK(__builtin_offsetof(FSpatialEntry, Position) == kExpectedPositionOffset);
    CHECK(__builtin_offsetof(FSpatialEntry, Radius) == kExpectedRadiusOffset);
    // The retail-documented i686 layout must remain exactly 0x14 on i686.
#if __SIZEOF_POINTER__ == 4
    CHECK(sizeof(FSpatialEntry) == 20);
#endif
}

// ---------------------------------------------------------------------------
// Layer 2: synthetic leaf-bucket replay over the pinned record.
// Mirrors FSpatialNode::CountUsed/AddEntry (common_spatial.cpp:469/480):
// used slots are the prefix before the first null Object; AddEntry fills the
// first empty slot and reports the bucket full.
// ---------------------------------------------------------------------------

static unsigned CountUsed(FSpatialEntry const* Slots)
{
    unsigned Used = 0;
    while (Used < 8 && Slots[Used].Object != nullptr)
        ++Used;
    return Used;
}

static bool AddSlot(FSpatialEntry* Slots, FSpatialEntry const& Entry)
{
    unsigned const Used = CountUsed(Slots);
    if (Used >= 8)
        return false;
    Slots[Used] = Entry;
    return true;
}

static void CheckSyntheticHostBehavior()
{
    static char Tag[24];  // distinct addressable objects (address = identity)
    FSpatialEntry Slots[8];
    std::memset(Slots, 0, sizeof(Slots));
    CHECK(CountUsed(Slots) == 0);

    for (unsigned i = 0; i < 8; ++i)
    {
        FSpatialEntry Entry;
        Entry.Object = &Tag[i];
        Entry.Position.x = float(i);
        Entry.Position.y = -float(i);
        Entry.Position.z = 0.5f;
        Entry.Radius = 1.0f;
        CHECK(AddSlot(Slots, Entry));
        CHECK(CountUsed(Slots) == i + 1);
    }
    CHECK(!AddSlot(Slots, FSpatialEntry{}));  // full

    // Pointer-sized Object values round-trip inside the pinned record, and
    // every positional/float field survives at its pinned offset byte-wise.
    for (unsigned i = 0; i < 8; ++i)
    {
        CHECK(Slots[i].Object == &Tag[i]);
        CHECK(Slots[i].Position.x == float(i));
        CHECK(Slots[i].Position.y == -float(i));
        CHECK(Slots[i].Position.z == 0.5f);
        CHECK(Slots[i].Radius == 1.0f);
    }

    // Erasing the tail shrinks the used prefix exactly like the production
    // "count up to the first empty one" rule.
    Slots[7].Object = nullptr;
    CHECK(CountUsed(Slots) == 7);
}

// ---------------------------------------------------------------------------
// Layer 3 (i686): production Common behavior vs brute-force ground truth.
// ---------------------------------------------------------------------------
#ifdef FL_SPATIAL_BEHAVIOR
#include "common_misc.h"  // Geometry::Sphere

static char ObjectTag[24];

// 20 spheres: center (2i-6, 0, 0), radius 1. Object identity = &ObjectTag[i].
struct Probe
{
    static const int N = 20;
    static float X(int i) { return float(2 * i - 6); }
    static float R() { return 1.0f; }
    static void* Id(int i) { return &ObjectTag[i]; }
};

static void FillEntries(FSpatialEntry* Entries)
{
    for (int i = 0; i < Probe::N; ++i)
    {
        Entries[i].Object = Probe::Id(i);
        Entries[i].Position.x = Probe::X(i);
        Entries[i].Position.y = 0.0f;
        Entries[i].Position.z = 0.0f;
        Entries[i].Radius = Probe::R();
    }
}

// Brute force ground truth with the production strict inequality:
// (EntryRadius + QueryRadius)^2 > dist^2 (common_spatial.cpp:1437).
static bool GroundHit(int i, float Cx, float Cr)
{
    double const Delta = double(Probe::X(i)) - double(Cx);
    double const Reach = double(Probe::R()) + double(Cr);
    return Reach * Reach > Delta * Delta;
}

// Run one query and assert exact set equality against the brute force.
static void CheckQuery(ISpatialPartition* Spatial, float Cx, float Cr, char const* Label)
{
    FSpatialQueryResult Result;
    Result.Capacity = 0x800;
    Result.Count = 0;
    Geometry::Sphere Query;
    Query.Center.x = Cx;
    Query.Center.y = 0.0f;
    Query.Center.z = 0.0f;
    Query.Radius = Cr;
    SpatialFill(Spatial, &Query, &Result);

    bool Seen[Probe::N] = {};
    for (unsigned k = 0; k < Result.Count; ++k)
    {
        bool Matched = false;
        for (int i = 0; i < Probe::N; ++i)
        {
            if (Result.Items[k] == Probe::Id(i))
            {
                CHECK(!Seen[i]);      // no duplicates
                Seen[i] = true;
                Matched = true;
            }
        }
        if (!Matched)
        {
            ++Failures;
            std::printf("FAIL %s: foreign pointer in result\n", Label);
        }
    }
    unsigned Expected = 0;
    for (int i = 0; i < Probe::N; ++i)
    {
        if (GroundHit(i, Cx, Cr) != Seen[i])
        {
            ++Failures;
            std::printf("FAIL %s: object %d expected=%d seen=%d\n",
                        Label, i, GroundHit(i, Cx, Cr) ? 1 : 0, Seen[i] ? 1 : 0);
        }
        Expected += GroundHit(i, Cx, Cr) ? 1u : 0u;
    }
    CHECK(Result.Count == Expected);
    std::printf("%s: Count=%u expected=%u  OK\n", Label, Result.Count, Expected);
}

static void CheckProductionBehavior()
{
    FSpatialEntry Entries[Probe::N];
    FillEntries(Entries);

    // -- BSP built by AddArray (20 entries > 8 per node forces splits).
    ISpatialPartition* Bsp = NewSpatial("BSP");
    CHECK(Bsp != nullptr);
    Bsp->AddArray(Entries, Probe::N);
    CheckQuery(Bsp, 3.0f, 1.5f,  "BSP/AddArray q1 {3.0 r1.5}");     // {4,5}
    CheckQuery(Bsp, 0.0f, 2.5f,  "BSP/AddArray q2 {0.0 r2.5}");     // {2,3,4}
    CheckQuery(Bsp, 3.5f, 1.5f,  "BSP/AddArray q3 exact-tie {3.5 r1.5}"); // tie excluded (strict >)
    CheckQuery(Bsp, 100.0f, 0.5f, "BSP/AddArray q-empty");          // {}

    // -- BSP built by single Adds (+0x10 slot), then Linear full-scan.
    ISpatialPartition* Bsp2 = NewSpatial("BSP");
    CHECK(Bsp2 != nullptr);
    for (int i = 0; i < Probe::N; ++i)
        SpatialAddObject(Bsp2, &Entries[i]);
    CheckQuery(Bsp2, 0.0f, 2.5f, "BSP/Add-loop");

    ISpatialPartition* Linear = NewSpatial("Linear");
    CHECK(Linear != nullptr);
    Linear->AddArray(Entries, Probe::N);
    CheckQuery(Linear, 0.0f, 2.5f, "Linear/AddArray");

    for (ISpatialPartition* Partition : {Bsp, Linear})
    {
        struct
        {
            std::uint32_t Words[6];
            std::uint32_t Following[6];
        } Status;
        std::memset(&Status, 0xa5, sizeof(Status));
        Partition->Slot24(Status.Words);
        for (std::uint32_t Word : Status.Words)
            CHECK(Word == 0);
        for (std::uint32_t Word : Status.Following)
            CHECK(Word == 0xa5a5a5a5u);
    }

    // -- AppendResult capacity semantics: cap 1 keeps exactly one pointer
    //    (from the ground-truth set) and a repeated query never resets Count.
    {
        FSpatialQueryResult Result;
        Result.Capacity = 1;
        Result.Count = 0;
        Geometry::Sphere Query;
        Query.Center.x = 0.0f;
        Query.Center.y = 0.0f;
        Query.Center.z = 0.0f;
        Query.Radius = 2.5f;
        SpatialFill(Bsp, &Query, &Result);
        CHECK(Result.Count == 1u);
        bool Known = false;
        for (int i = 0; i < Probe::N; ++i)
            Known |= Result.Items[0] == Probe::Id(i);
        CHECK(Known);
        SpatialFill(Bsp, &Query, &Result);   // queries append, never reset
        CHECK(Result.Count == 1u);
    }

    // -- Remove (+0x0c): the object is gone from later BSP queries.
    //    (LinearPartition::Remove intentionally keeps the array entry --
    //    documented reconstruction semantics, not asserted here.)
    Bsp->Remove(Probe::Id(3));
    {
        FSpatialQueryResult Result;
        Result.Capacity = 0x800;
        Result.Count = 0;
        Geometry::Sphere Query;
        Query.Center.x = 0.0f;
        Query.Center.y = 0.0f;
        Query.Center.z = 0.0f;
        Query.Radius = 2.5f;
        SpatialFill(Bsp, &Query, &Result);
        bool Found = false;
        for (unsigned k = 0; k < Result.Count; ++k)
            Found |= Result.Items[k] == Probe::Id(3);
        CHECK(!Found);
        std::printf("BSP/Remove: object 3 absent from query  OK\n");
    }

    // -- Clear (+0x08): every partition goes empty.
    Bsp->Clear();
    {
        FSpatialQueryResult Result;
        Result.Capacity = 0x800;
        Result.Count = 0;
        Geometry::Sphere Query;
        Query.Center.x = 0.0f;
        Query.Center.y = 0.0f;
        Query.Center.z = 0.0f;
        Query.Radius = 1000.0f;
        SpatialFill(Bsp, &Query, &Result);
        CHECK(Result.Count == 0u);
        std::printf("BSP/Clear: Count=0  OK\n");
    }

    FreeSpatial(Bsp);
    FreeSpatial(Bsp2);
    FreeSpatial(Linear);
}
#endif  // FL_SPATIAL_BEHAVIOR

int main()
{
    std::printf("native_spatial_layout: pointer width %zu\n", sizeof(void*));
    CheckLayout();
    CheckSyntheticHostBehavior();
#ifdef FL_SPATIAL_BEHAVIOR
    std::printf("production Common behavior: ENABLED\n");
    CheckProductionBehavior();
#else
    std::printf("production Common behavior: layout-only build (see README)\n");
#endif
    if (Failures != 0)
    {
        std::printf("RESULT: %d FAILURE(S)\n", Failures);
        return 1;
    }
    std::printf("RESULT: PASS\n");
    return 0;
}
