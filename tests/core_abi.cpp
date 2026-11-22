#include "dacom.h"
#include "readfile.h"
#include "x86math.h"
#include "engine/engbase.h"
#include "system.h"
#include <cstdio>
#include <type_traits>

static_assert(sizeof(void*) == 4, "native engine bring-up targets i686");
static_assert(sizeof(GENRESULT) == 4 && sizeof(unsigned long) == 4, "DACOM words are 32-bit");
static_assert(sizeof(AGGDESC) == 8 && sizeof(FMathDesc) == 12, "DACOM descriptor ABI");
static_assert(sizeof(FFileSystemDesc) == 64, "filesystem descriptor ABI");
static_assert(sizeof(FVector) == 12 && sizeof(FMatrix) == 36 && sizeof(FTransform) == 48,
              "math descriptors retain their wire/storage dimensions");
static_assert(!std::has_virtual_destructor<IDAComponent>::value, "no extra DACOM vtable slot");

int main()
{
    std::puts("Actual DACOM/ReadFile/math/EngBase/system header ABI compiled with assertions active");
    return 0;
}
