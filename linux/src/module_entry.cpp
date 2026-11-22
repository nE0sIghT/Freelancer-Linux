#include "dacom.h"
#include <cstdarg>
#include <cstdio>

BOOL WINAPI FL_NATIVE_DLLMAIN(HINSTANCE, DWORD, LPVOID);
namespace
{
    void* instance = nullptr;
    bool initialized = false;
#if defined(FL_NATIVE_DACOM)
    void NativeDump(int, const char* format, ...)
    {
        va_list arguments;
        va_start(arguments, format);
        std::vfprintf(stderr, format, arguments);
        va_end(arguments);
    }
#endif
}

extern "C" int FL_ModuleInitialize(void* module)
{
    if (initialized) return 1;
    if (!FL_NATIVE_DLLMAIN(module, DLL_PROCESS_ATTACH, nullptr)) return 0;
    instance = module;
    initialized = true;
#if defined(FL_NATIVE_DACOM)
    FDUMP = NativeDump;
#endif
    return 1;
}

extern "C" void FL_ModuleShutdown()
{
    if (!initialized) return;
    FL_NATIVE_DLLMAIN(instance, DLL_PROCESS_DETACH, nullptr);
    initialized = false;
    instance = nullptr;
}
