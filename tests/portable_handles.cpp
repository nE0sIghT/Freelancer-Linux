#include "handle_value.h"
#include "facet_offset.h"
#include <cstdlib>
#include <cstdio>
#include <limits>
#include <thread>
#include <vector>

static void Check(bool ok, const char* message)
{
    if (!ok) { std::fprintf(stderr, "%s\n", message); std::abort(); }
}

struct First { virtual int ReadFirst() { return 11; } int Data = 0; };
struct Second { virtual int ReadSecond() { return 22; } int Data = 0; };
struct Both : First, Second {};

int main()
{
    static_assert(sizeof(HandleValue::Value) == 4, "handles are 32-bit words even on LP64");
    int object = 42;
    Check(HandleValue::Of(nullptr) == 0 && !HandleValue::ObjectOf(0), "null handle identity");
    const auto token = HandleValue::Of(&object);
    Check(token && token != UINT32_MAX && HandleValue::Of(&object) == token &&
          HandleValue::To<int>(token) == &object, "stable typed handle round trip");
    std::vector<std::thread> workers;
    for (int i = 0; i < 8; ++i)
        workers.emplace_back([&] {
            for (int n = 0; n < 1000; ++n)
                Check(HandleValue::Of(&object) == token && HandleValue::To<int>(token) == &object,
                      "concurrent handle lookup");
        });
    for (auto& worker : workers) worker.join();
    HandleValue::Forget(&object);
    if constexpr (sizeof(void*) > 4) {
        Check(!HandleValue::ObjectOf(token) && !HandleValue::ObjectOf(UINT32_MAX), "forgotten and reserved ids");
        const auto replacement = HandleValue::Of(&object);
        Check(replacement != token && HandleValue::To<int>(replacement) == &object, "address reuse gets a new id");
        HandleValue::Forget(&object);
    } else {
        Check(HandleValue::Of(&object) == reinterpret_cast<std::uintptr_t>(&object), "i686 address identity");
    }
    for (int i = 0; i < 10000; ++i) {
        int temporary = i;
        Check(*HandleValue::To<int>(HandleValue::Of(&temporary)) == i, "repeated object lifetime");
        HandleValue::Forget(&temporary);
    }
    Both both;
    const auto actual = reinterpret_cast<const char*>(static_cast<Second*>(&both)) -
                        reinterpret_cast<const char*>(&both);
    Check(FL_FACET_OFFSET(4, Both, Second) == actual && actual != 4,
          "native facet offset comes from actual class layout, including i686");
    std::puts("Native handle widths/lifetimes/concurrency and facet offsets passed");
}
