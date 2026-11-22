#include "linux_port/native_com.h"
#include "linux_port/win32_dx_macros.h"
#include <atomic>
#include <cstdio>
#include <future>
#include <new>

static int Checks, Failures;
#define CHECK(expr) do { ++Checks; if (!(expr)) { \
    std::fprintf(stderr,"line %d: %s\n",__LINE__,#expr); ++Failures; } } while (0)
static const GUID Class{0x1234,1,2,{3,4,5,6,7,8,9,10}};
static const GUID Interface{0x1235,1,2,{3,4,5,6,7,8,9,10}};
static std::atomic<int> Alive{0};
struct Component final : IUnknown {
    Component() { ++Alive; }
    HRESULT QueryInterface(REFIID iid, void** output) override {
        if (!output) return static_cast<HRESULT>(0x80004003u);
        *output = nullptr;
        if (!(iid == Interface)) return static_cast<HRESULT>(0x80004002u);
        *output = this; AddRef(); return 0;
    }
    ULONG AddRef() override { return ++refs; }
    ULONG Release() override { const auto n = --refs; if (!n) { --Alive; delete this; } return n; }
    std::atomic<ULONG> refs{1};
};
static HRESULT Factory(REFIID iid, void** output) {
    if (!(iid == Interface)) return static_cast<HRESULT>(0x80004002u);
    *output = new Component; return 0;
}
static HRESULT EmptyFactory(REFIID, void**) { return 0; }
static HRESULT ThrowFactory(REFIID, void** output) { *output = reinterpret_cast<void*>(1); throw std::bad_alloc(); }
int main()
{
    void* result = reinterpret_cast<void*>(1);
    CHECK(CoCreateInstance(Class,nullptr,1,Interface,&result) == static_cast<HRESULT>(0x80040154u));
    CHECK(!result);
    CHECK(!fl_port::register_com_class(Class,nullptr));
    CHECK(fl_port::register_com_class(Class,Factory));
    CHECK(!fl_port::register_com_class(Class,Factory));
    CHECK(CoCreateInstance(Class,nullptr,1,Interface,nullptr) == static_cast<HRESULT>(0x80004003u));
    CHECK(CoCreateInstance(Class,reinterpret_cast<void*>(1),1,Interface,&result) < 0 && !result);
    CHECK(CoCreateInstance(Class,nullptr,4,Interface,&result) < 0 && !result);
    GUID other = Class; ++other.Data4[7];
    CHECK(CoCreateInstance(other,nullptr,1,Interface,&result) < 0 && !result);
    CHECK(CoCreateInstance(Class,nullptr,1,other,&result) < 0 && !result);
    CHECK(CoCreateInstance(Class,nullptr,1,Interface,&result) == 0 && result && Alive == 1);
    auto* object = static_cast<IUnknown*>(result);
    void* again = nullptr;
    CHECK(object->QueryInterface(Interface,&again) == 0 && again == object);
    CHECK(object->Release() == 1);
    CHECK(static_cast<IUnknown*>(again)->Release() == 0 && Alive == 0);
    std::future<bool> threads[4];
    for (auto& thread : threads) thread = std::async(std::launch::async,[] {
        for (int i = 0; i < 100; ++i) {
            void* value = nullptr;
            if (CoCreateInstance(Class,nullptr,1,Interface,&value) != 0 || !value) return false;
            static_cast<IUnknown*>(value)->Release();
        }
        return true;
    });
    for (auto& thread : threads) CHECK(thread.get());
    CHECK(Alive == 0);
    CHECK(fl_port::unregister_com_class(Class));
    CHECK(!fl_port::unregister_com_class(Class));
    CHECK(CoCreateInstance(Class,nullptr,1,Interface,&result) < 0 && !result);
    CHECK(fl_port::register_com_class(Class,EmptyFactory));
    CHECK(CoCreateInstance(Class,nullptr,1,Interface,&result) < 0 && !result);
    CHECK(fl_port::unregister_com_class(Class));
    CHECK(fl_port::register_com_class(Class,ThrowFactory));
    CHECK(CoCreateInstance(Class,nullptr,1,Interface,&result) == static_cast<HRESULT>(0x8007000eu) && !result);
    CHECK(fl_port::unregister_com_class(Class));
    std::printf("checks=%d failures=%d\n",Checks,Failures);
    return Failures ? 1 : 0;
}
