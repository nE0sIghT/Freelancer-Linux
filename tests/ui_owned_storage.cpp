#include "texture_shapes.h"
#include "cli_nebula.h"
#include "cli_asteroid.h"
#include "cli_asteroid_med.h"
#include "texture_panels.h"
#include <cstdio>
#include <cstdlib>
#include <new>

static unsigned Allocations = 0, Frees = 0;
static bool FailNext = false;

void* operator new(std::size_t size)
{
    if (FailNext) { FailNext = false; throw std::bad_alloc(); }
    void* p = std::malloc(size ? size : 1);
    if (!p) throw std::bad_alloc();
    ++Allocations;
    return p;
}
void operator delete(void* p) noexcept
{
    if (p) ++Frees;
    std::free(p);
}
void operator delete(void* p, std::size_t) noexcept { operator delete(p); }

using Map = std::map<unsigned, unsigned>;
using Slot = FOwningSlot<Map>;
static_assert(sizeof(void*) == 4 && sizeof(Map) == 24, "actual native i686 STL");
static_assert(sizeof(FShapeDB) == 8 && sizeof(Slot) == 4, "owned storage leaves positive padding");
static_assert(offsetof(FCliAsteroid, MapAt08) % alignof(Slot) == 0, "cube map slot offset alignment");
static_assert(offsetof(FCliAsteroid, ShapeDbE0) % alignof(FShapeDB) == 0, "ShapeDB slot offset alignment");
static_assert(sizeof(FTexturePanels) == 0x78 && sizeof(FCliAsteroid) == 0x238, "reserved owner extents");

static void Check(bool ok, const char* message)
{
    if (!ok) { std::fprintf(stderr, "%s\n", message); std::abort(); }
}

struct FailingOwner
{
    Slot Value;
    FailingOwner() { throw 1; }
};
struct FailingContainer
{
    FailingContainer() { throw 2; }
};

int main()
{
    alignas(Slot) unsigned char storage[0x14]{};
    Slot* slot = new (storage) Slot;
    slot->Handle().emplace(7, 11);
    const auto* cached = &*slot->Handle().begin();
    slot->Handle().emplace(9, 13);
    Check(cached == &*slot->Handle().begin() && cached->second == 11, "map insertion preserves cached node identity");
    const Slot& readOnly = *slot;
    Check(readOnly.Handle().size() == 2, "const slot access");
    for (std::size_t i = sizeof(Slot); i < sizeof(storage); ++i)
        Check(storage[i] == 0, "placement construction does not touch reserved padding");
    slot->~Slot();
    Check(Allocations == Frees, "actual map and nodes are deallocated");
    FailNext = true;
    bool failed = false;
    try { Slot value; } catch (const std::bad_alloc&) { failed = true; }
    Check(failed && Allocations == Frees, "allocation failure propagates without leaking");
    try { FailingOwner owner; } catch (int) {}
    Check(Allocations == Frees, "owner construction failure releases the completed slot");
    try { FOwningSlot<FailingContainer> value; } catch (int) {}
    Check(Allocations == Frees, "pointee constructor failure releases its allocation");
    std::puts("Native UI slot layout, placement, cache stability and real allocation cleanup passed");
}
