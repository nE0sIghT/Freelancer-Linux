#include "linux_port/native_com.h"
#include <dplay8.h>
#include <map>
#include <mutex>
#include <new>

namespace {
// The recursive lock permits nested activation. Unregistration on another
// thread waits for factory calls to finish before its code can be unloaded.
std::recursive_mutex factoryMutex;
std::map<GUID, fl_port::NativeComFactory> factories;
constexpr HRESULT ClassNotRegistered = static_cast<HRESULT>(0x80040154u);
}
namespace fl_port {
HRESULT create_directplay_address(REFIID iid, void** output);
#ifdef FL_NATIVE_DIRECTPLAY_TRANSPORT
HRESULT create_directplay_server(REFIID iid, void** output);
HRESULT create_directplay_client(REFIID iid, void** output);
#endif

bool register_com_class(REFCLSID clsid, NativeComFactory factory)
{
    if (!factory) { SetLastError(87); return false; }
    std::lock_guard<std::recursive_mutex> lock(factoryMutex);
    try {
        if (!factories.emplace(clsid,factory).second) { SetLastError(183); return false; }
        return true;
    } catch (const std::bad_alloc&) { SetLastError(8); return false; }
}
bool unregister_com_class(REFCLSID clsid)
{
    std::lock_guard<std::recursive_mutex> lock(factoryMutex);
    if (!factories.erase(clsid)) { SetLastError(2); return false; }
    return true;
}
}
HRESULT WINAPI CoCreateInstance(REFCLSID clsid, void* outer, DWORD context, REFIID iid, void** output)
{
    if (!output) return static_cast<HRESULT>(0x80004003u); // E_POINTER
    *output = nullptr;
    if (outer) return static_cast<HRESULT>(0x80040110u); // CLASS_E_NOAGGREGATION
    if (!(context & 1)) return static_cast<HRESULT>(0x80004001u); // in-process servers only
    std::lock_guard<std::recursive_mutex> lock(factoryMutex);
    const auto it = factories.find(clsid);
    // Copy before invocation: a reentrant registration can change the map.
    auto factory = it != factories.end() ? it->second : nullptr;
    if (!factory && clsid == CLSID_DirectPlay8Address)
        factory = fl_port::create_directplay_address;
#ifdef FL_NATIVE_DIRECTPLAY_TRANSPORT
    if (!factory && clsid == CLSID_DirectPlay8Server)
        factory = fl_port::create_directplay_server;
    if (!factory && clsid == CLSID_DirectPlay8Client)
        factory = fl_port::create_directplay_client;
#endif
    if (!factory) return ClassNotRegistered;
    try {
        const HRESULT result = factory(iid,output);
        if (result >= 0 && !*output) return static_cast<HRESULT>(0x8000ffffu);
        if (result < 0) *output = nullptr;
        return result;
    } catch (const std::bad_alloc&) { *output = nullptr; return static_cast<HRESULT>(0x8007000eu); }
    catch (...) { *output = nullptr; return static_cast<HRESULT>(0x80004005u); }
}
