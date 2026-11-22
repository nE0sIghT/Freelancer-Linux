#include "handle_value.h"
#include <dlfcn.h>
#include <cstdio>
#include <cstdlib>

static void Check(bool ok, const char* message)
{
    if (!ok) { std::fprintf(stderr, "%s\n", message); std::abort(); }
}

int main(int argc, char** argv)
{
    Check(argc == 3, "module-scope test needs two module paths");
    int own = 41;
    const auto mainId = HandleValue::Of(&own);
    void* first = dlopen(argv[1], RTLD_NOW | RTLD_GLOBAL);
    void* second = dlopen(argv[2], RTLD_NOW | RTLD_GLOBAL);
    Check(first && second, "open two globally visible ELF modules");
    using Make = std::uint32_t (*)();
    using Resolve = const int* (*)(std::uint32_t);
    using Forget = void (*)();
    const auto makeA = reinterpret_cast<Make>(dlsym(first, "fl_test_make"));
    const auto makeB = reinterpret_cast<Make>(dlsym(second, "fl_test_make"));
    const auto getA = reinterpret_cast<Resolve>(dlsym(first, "fl_test_resolve"));
    const auto getB = reinterpret_cast<Resolve>(dlsym(second, "fl_test_resolve"));
    const auto forgetA = reinterpret_cast<Forget>(dlsym(first, "fl_test_forget"));
    const auto forgetB = reinterpret_cast<Forget>(dlsym(second, "fl_test_forget"));
    Check(makeA && makeB && getA && getB && forgetA && forgetB, "module test exports");
    const auto a = makeA(), b = makeB();
    Check(getA(a) && *getA(a) == 17 && getB(b) && *getB(b) == 29 &&
          HandleValue::To<int>(mainId) == &own, "each owner decodes its own object");
    if constexpr (sizeof(void*) > 4) {
        Check(a == b && a == mainId, "module-local tables each allocate their own first id");
        forgetA();
        Check(!getA(a) && getB(b) && *getB(b) == 29 && HandleValue::To<int>(mainId) == &own,
              "forget in one module cannot erase another module's id");
    } else {
        forgetA();
    }
    forgetB();
    HandleValue::Forget(&own);
    Check(dlclose(second) == 0 && dlclose(first) == 0, "module table teardown");
    std::puts("ELF module-local handle ownership passed");
}
