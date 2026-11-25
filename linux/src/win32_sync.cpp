#include "linux_port/win32_sync.h"
#include "linux_port/native_primitives.h"
#include <sys/syscall.h>
#include <unistd.h>

namespace
{
    struct ThreadStart { LPTHREAD_START_ROUTINE run; void* argument; };
    std::uint32_t RunThread(void* context)
    {
        const auto* start = static_cast<ThreadStart*>(context);
        return start->run(start->argument);
    }
    void DestroyThread(void* context) { delete static_cast<ThreadStart*>(context); }
    template<class Result> Result WithError(Result result)
    {
        if (!result) SetLastError(fl_sync_error());
        return result;
    }
}

HANDLE CreateEventA(void*, BOOL manual, BOOL initial, const char* name)
{ return WithError(fl_sync_event(manual, initial, name)); }
BOOL SetEvent(HANDLE event) { return WithError(fl_sync_set(event)); }
BOOL ResetEvent(HANDLE event) { return WithError(fl_sync_reset(event)); }
HANDLE CreateMutexA(void*, BOOL owner, LPCSTR name) { return WithError(fl_sync_mutex(owner, name)); }
BOOL ReleaseMutex(HANDLE mutex) { return WithError(fl_sync_release_mutex(mutex)); }
DWORD WaitForMultipleObjects(DWORD count, const HANDLE* handles, BOOL all, DWORD timeout)
{
    const auto result = fl_sync_wait(count, handles, all, timeout);
    if (result == WAIT_FAILED) SetLastError(fl_sync_error());
    return result;
}
DWORD WaitForSingleObject(HANDLE handle, DWORD timeout)
{ return WaitForMultipleObjects(1, &handle, FALSE, timeout); }
BOOL fl_port_close_handle_if_event(HANDLE handle)
{
    const int kind = fl_sync_kind(handle);
    return (kind == 1 || kind == 3) && fl_sync_close(handle);
}
BOOL fl_port_is_event_handle(HANDLE handle) { return fl_sync_kind(handle) == 1; }
BOOL fl_port_close_handle_if_thread(HANDLE handle)
{ return fl_sync_kind(handle) == 2 && fl_sync_close(handle); }
HANDLE CreateThread(void*, SIZE_T stack, LPTHREAD_START_ROUTINE run, LPVOID argument,
                    DWORD flags, DWORD* id)
{
    if (!run) { SetLastError(87); return nullptr; }
    return WithError(fl_sync_thread(stack, RunThread, new ThreadStart{run, argument},
                                    DestroyThread, flags, id));
}
HANDLE CreateThread(void* attrs, SIZE_T stack, LPTHREAD_START_ROUTINE run, LPVOID argument,
                    DWORD flags, unsigned long* id)
{
    DWORD value = 0;
    const auto handle = CreateThread(attrs, stack, run, argument, flags, &value);
    if (id) *id = value;
    return handle;
}
HANDLE CreateThread(void* attrs, SIZE_T stack, LPTHREAD_START_ROUTINE run, LPVOID argument,
                    DWORD flags, std::nullptr_t)
{ return CreateThread(attrs, stack, run, argument, flags, static_cast<DWORD*>(nullptr)); }
DWORD ResumeThread(HANDLE handle)
{
    const auto result = fl_sync_resume(handle);
    if (result == 0xffffffffu) SetLastError(fl_sync_error());
    return result;
}
BOOL SetThreadPriority(HANDLE handle, int priority) { return WithError(fl_sync_priority(handle, priority)); }
DWORD GetCurrentThreadId() { return static_cast<DWORD>(::syscall(SYS_gettid)); }
DWORD TlsAlloc()
{
    const auto slot = fl_sync_tls_alloc();
    if (slot == 0xffffffffu) SetLastError(fl_sync_error());
    return slot;
}
BOOL TlsFree(DWORD slot) { return WithError(fl_sync_tls_free(slot)); }
LPVOID TlsGetValue(DWORD slot)
{
    auto* value = fl_sync_tls_get(slot);
    SetLastError(fl_sync_error());
    return value;
}
BOOL TlsSetValue(DWORD slot, LPVOID value) { return WithError(fl_sync_tls_set(slot, value)); }
