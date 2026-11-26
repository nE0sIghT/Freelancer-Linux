#include "ivp_compact_builder/ivp_surface_builder_pointsoup.h"
#include <cstddef>
#include <cstdio>

#ifdef FL_TEST_IVP_BIG_VECTOR
#include "ivp_physics/ivp_surface_manager.h"
#include "ivp_utility/ivp_u_bigvector.h"

static bool grow_big_vector()
{
    struct {
        IVP_SurfaceManager_OutList list;
        void* buffer[4];
    } storage{{4, 0, nullptr}, {}};
    static_assert(offsetof(decltype(storage), buffer) == sizeof(storage.list));
    auto& list = storage.list;
    list.Elems = storage.buffer;
    int values[70]{};
    for (auto& value : values)
    {
        IVP_U_BigVector_EnsureRoom(&list);
        list.Elems[list.Count++] = &value;
    }
    bool valid = list.Capacity == 79 && list.Count == 70;
    for (int i = 0; i < list.Count; ++i)
        valid &= list.Elems[i] == &values[i];
    std::free(list.Elems);
    return valid;
}
#endif

int main()
{
    constexpr bool wide = sizeof(void*) == 8;
    using Vector = IVP_U_Vector<int>;
    static_assert(sizeof(Vector) == (wide ? 16 : 8));
    static_assert(offsetof(Vector, elems) == (wide ? 8 : 4));
    static_assert(sizeof(IVP_U_Vector_Fixed<int, 8>) == (wide ? 80 : 40));
    static_assert(offsetof(IVP_SurMan_PS_Plane, points) == 16);

    int values[70]{};
    Vector heap(8);
    IVP_U_Vector_Fixed<int, 8> local;
    if (local.elems != local.Buffer) return 1;
    local.Add(&values[0]);
    local.Clear();
    if (local.Len() != 0 || local.memsize != 8 || local.elems != local.Buffer) return 2;

    for (int i = 0; i < 70; ++i)
    {
        heap.Add(&values[i]);
        local.Add(&values[i]);
    }
    if (heap.Len() != 70 || local.Len() != 70 || local.elems == local.Buffer) return 3;
    for (int i = 0; i < 70; ++i)
        if (heap[i] != &values[i] || local[i] != &values[i]) return 4;
    local.Clear();
    if (local.Len() != 0 || local.memsize != 0 || local.elems != nullptr) return 5;
#ifdef FL_TEST_IVP_BIG_VECTOR
    if (!grow_big_vector()) return 6;
#endif
    std::printf("IVP vector layout and growth passed (%zu-bit pointers)\n", sizeof(void*) * 8);
}
