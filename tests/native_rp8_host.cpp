#include "RP8.h"
#include "d3dx8tex.h"
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <type_traits>

static void require(bool condition,const char* message)
{
    if (!condition) { std::fprintf(stderr,"RP8 host: %s\n",message); std::abort(); }
}
static_assert(offsetof(FDirectX8, MovieTexture_) ==
              offsetof(FDirectX8, Inner_) + sizeof(FRp8Inner),
              "native movie state follows the inner facet");
#if UINTPTR_MAX == UINT32_MAX
static_assert(offsetof(FDirectX8, MovieTexture_) == 0x230c,
              "i686 retains the retail object prefix");
#endif
static_assert(std::is_same<decltype(&D3DXGetImageInfoFromFileInMemory),
              HRESULT (*)(const void*,UINT,D3DXIMAGE_INFO*)>::value,"native D3DX C function type");
int main()
{
    // Exercise the exact production host-slot template, including references
    // surviving independent copies and assignment, with the surrounding bytes
    // retained. No fake pipeline/device or copied container implementation.
    struct Slots {
        unsigned before=0x13579bdf;
        TRp8Slot<std::map<int,int>,0x14> maps[8];
        unsigned after=0x2468ace0;
        TRp8Slot<std::vector<int>,0x10> vector;
    };
    auto slots=std::make_unique<Slots>();
    for (int i=0;i<8;++i) slots->maps[i].Value[i]=i*17;
    auto copied=std::make_unique<Slots>(*slots);
    slots->maps[3].Value.clear();
    require(copied->maps[3].Value.at(3)==51,"copied slot owns an independent native map");
    slots->maps[3]=copied->maps[3];
    copied->maps[3].Value.clear();
    require(slots->maps[3].Value.at(3)==51,"assignment preserves its own reference and storage");
    slots->vector.Value={1,2,3};
    auto vector=slots->vector;
    slots->vector.Value.push_back(4);
    require(vector.Value.size()==3 && slots->vector.Value.size()==4,"vector ownership is independent");
    require(slots->before==0x13579bdf && slots->after==0x2468ace0,"fixed array slots do not corrupt neighbours");
    std::puts("Actual RP8 host slot ownership and layout checks passed");
}
