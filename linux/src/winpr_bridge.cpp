#include "linux_port/winpr_bridge.h"
#include <winpr/error.h>
#include <winpr/handle.h>
#include <winpr/synch.h>
#include <winpr/thread.h>
#include <winpr/rpc.h>
#include <winpr/crypto.h>
#include <winpr/sysinfo.h>
#include <cstring>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <vector>
#include <mutex>
#include <unordered_map>
#include <limits>

extern "C" void fl_system_time(void* value, int local)
{
    static_assert(sizeof(SYSTEMTIME) == 16, "WinPR calendar value layout");
    SYSTEMTIME time{};
    if (local) GetLocalTime(&time);
    else GetSystemTime(&time);
    std::memcpy(value, &time, sizeof(time));
}

extern "C" std::uint32_t fl_uuid_create(void* value)
{
    static_assert(sizeof(UUID) == 16, "WinPR UUID layout");
    if (!value) return RPC_S_INVALID_ARG;
    UUID uuid{};
    // WinPR 3.15 UuidCreate returns unchecked random bytes without UUID bit fields.
    // Use its checked RNG and construct a random UUID in the native GUID layout.
    if (winpr_RAND(reinterpret_cast<BYTE*>(&uuid), sizeof(uuid)) != 0) return RPC_S_OUT_OF_RESOURCES;
    uuid.Data3 = static_cast<UINT16>((uuid.Data3 & 0x0fff) | 0x4000);
    uuid.Data4[0] = static_cast<BYTE>((uuid.Data4[0] & 0x3f) | 0x80);
    std::memcpy(value, &uuid, sizeof(uuid));
    return RPC_S_OK;
}

namespace
{
    struct ThreadStart
    {
        std::atomic<unsigned> references{2}; // handle and callback
        std::atomic<bool> scheduled{false};
        std::uint32_t (*run)(void*);
        void* context;
        void (*destroy)(void*);
    };
    struct Entry
    {
        int kind;
        ThreadStart* thread = nullptr;
        bool autoReset = false;
        unsigned retained = 0;
        bool closed = false;
    };
    std::mutex registryMutex;
    std::condition_variable changed;
    std::unordered_map<void*, Entry> registry;

    void Release(ThreadStart* start)
    {
        if (start->references.fetch_sub(1) == 1) delete start;
    }
    DWORD RunThread(void* argument)
    {
        auto* start = static_cast<ThreadStart*>(argument);
        const auto result = start->run(start->context);
        start->destroy(start->context);
        changed.notify_all();
        Release(start);
        return result;
    }
    void* Register(void* handle, int kind, ThreadStart* thread = nullptr, bool autoReset = false)
    {
        if (handle)
        {
            std::lock_guard<std::mutex> lock(registryMutex);
            registry.emplace(handle, Entry{kind, thread, autoReset});
        }
        return handle;
    }
}

extern "C" void* fl_sync_event(int manual, int initial, const char* name)
{
    // WinPR 3.15 does not implement auto-reset events. Consumption is serialized
    // in fl_sync_wait, including WaitAll failure without consuming any event.
    return Register(CreateEventA(nullptr, TRUE, initial, name), 1, nullptr, !manual);
}
extern "C" int fl_sync_set(void* handle)
{
    std::lock_guard<std::mutex> lock(registryMutex);
    const auto entry = registry.find(handle);
    if (entry == registry.end() || entry->second.closed)
    { SetLastError(ERROR_INVALID_HANDLE); return FALSE; }
    const int result = SetEvent(handle);
    changed.notify_all();
    return result;
}
extern "C" int fl_sync_reset(void* handle)
{
    std::lock_guard<std::mutex> lock(registryMutex);
    const auto entry = registry.find(handle);
    if (entry == registry.end() || entry->second.closed)
    { SetLastError(ERROR_INVALID_HANDLE); return FALSE; }
    return ResetEvent(handle);
}
extern "C" void* fl_sync_mutex(int owner, const char* name)
{
    return Register(CreateMutexA(nullptr, owner, name), 3);
}
extern "C" int fl_sync_release_mutex(void* handle)
{
    std::lock_guard<std::mutex> lock(registryMutex);
    const auto entry = registry.find(handle);
    if (entry == registry.end() || entry->second.closed)
    { SetLastError(ERROR_INVALID_HANDLE); return FALSE; }
    const int result = ReleaseMutex(handle);
    changed.notify_all();
    return result;
}
extern "C" std::uint32_t fl_sync_wait(std::uint32_t count, void* const* handles,
                                      int all, std::uint32_t timeout)
{
    if (!handles || !count || count > MAXIMUM_WAIT_OBJECTS)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return WAIT_FAILED;
    }
    for (std::uint32_t i = 0; i < count; ++i)
        for (std::uint32_t j = 0; j < i; ++j)
            if (handles[i] == handles[j])
            { SetLastError(ERROR_INVALID_PARAMETER); return WAIT_FAILED; }
    const auto began = std::chrono::steady_clock::now();
    std::unique_lock<std::mutex> lock(registryMutex);
    const auto threadStatus = [&](void* handle) {
        // WinPR has no native thread to join before the initial ResumeThread.
        const auto candidate = registry.find(handle);
        if (!candidate->second.thread->scheduled.load()) return DWORD{WAIT_TIMEOUT};
        // WinPR can join here; thread-local destructors may use our events.
        lock.unlock();
        const DWORD status = WaitForSingleObject(handle, 0);
        lock.lock();
        const auto current = registry.find(handle);
        if (current == registry.end() || current->second.closed)
        {
            SetLastError(ERROR_INVALID_HANDLE);
            return DWORD{WAIT_FAILED};
        }
        return status;
    };
    for (;;)
    {
        bool allReady = true;
        bool abandoned = false;
        std::vector<void*> acquiredMutexes;
        bool threadsReady = true;
        if (all)
        {
            // Finish thread waits before taking any candidate mutex. A thread's
            // TLS cleanup may need the same mutex that WaitAll will acquire.
            for (std::uint32_t i = 0; i < count; ++i)
            {
                const auto current = registry.find(handles[i]);
                if (current == registry.end() || current->second.closed)
                {
                    SetLastError(ERROR_INVALID_HANDLE);
                    return WAIT_FAILED;
                }
                if (current->second.thread)
                {
                    const DWORD status = threadStatus(handles[i]);
                    if (status == WAIT_FAILED) return WAIT_FAILED;
                    threadsReady = threadsReady && status == WAIT_OBJECT_0;
                }
            }
        }
        allReady = threadsReady;
        for (std::uint32_t i = 0; threadsReady && i < count; ++i)
        {
            const auto it = registry.find(handles[i]);
            if (it == registry.end() || it->second.closed)
            {
                for (void* mutex : acquiredMutexes) ReleaseMutex(mutex);
                SetLastError(ERROR_INVALID_HANDLE);
                return WAIT_FAILED;
            }
            const auto entry = it->second;
            const DWORD status = entry.thread ?
                (all ? WAIT_OBJECT_0 : threadStatus(handles[i])) :
                WaitForSingleObject(handles[i], 0);
            if (status == WAIT_FAILED)
            {
                for (void* mutex : acquiredMutexes) ReleaseMutex(mutex);
                return WAIT_FAILED;
            }
            const bool ready = status == WAIT_OBJECT_0 || status == WAIT_ABANDONED;
            allReady = allReady && ready;
            abandoned = abandoned || status == WAIT_ABANDONED;
            if (!all && ready)
            {
                if (entry.autoReset) ResetEvent(handles[i]);
                return (status == WAIT_ABANDONED ? WAIT_ABANDONED : WAIT_OBJECT_0) + i;
            }
            if (all && ready && entry.kind == 3) acquiredMutexes.push_back(handles[i]);
        }
        if (all && allReady)
        {
            for (std::uint32_t i = 0; i < count; ++i)
                if (registry.at(handles[i]).autoReset) ResetEvent(handles[i]);
            return abandoned ? WAIT_ABANDONED : WAIT_OBJECT_0;
        }
        for (void* mutex : acquiredMutexes) ReleaseMutex(mutex);
        const auto elapsed = std::chrono::steady_clock::now() - began;
        if (timeout != INFINITE && elapsed >= std::chrono::milliseconds(timeout)) return WAIT_TIMEOUT;
        // Set/reset/release/completion notify this queue. The bounded fallback also
        // observes WinPR mutex abandonment without owning its implementation.
        changed.wait_for(lock, std::chrono::milliseconds(1));
    }
}
extern "C" int fl_sync_kind(void* handle)
{
    std::lock_guard<std::mutex> lock(registryMutex);
    const auto it = registry.find(handle);
    return it == registry.end() || it->second.closed ? 0 : it->second.kind;
}
extern "C" int fl_sync_event_open(void* handle)
{
    std::lock_guard<std::mutex> lock(registryMutex);
    const auto it = registry.find(handle);
    return it != registry.end() && it->second.kind == 1 && !it->second.closed;
}
extern "C" int fl_sync_acquire_handle(void* handle)
{
    std::lock_guard<std::mutex> lock(registryMutex);
    const auto it = registry.find(handle);
    if (it == registry.end() || it->second.kind != 1 || it->second.closed)
    { SetLastError(ERROR_INVALID_HANDLE); return FALSE; }
    if (it->second.retained == std::numeric_limits<unsigned>::max())
    { SetLastError(ERROR_NOT_ENOUGH_MEMORY); return FALSE; }
    ++it->second.retained;
    return TRUE;
}
extern "C" int fl_sync_release_handle(void* handle)
{
    std::unique_lock<std::mutex> lock(registryMutex);
    const auto it = registry.find(handle);
    if (it == registry.end() || it->second.kind != 1 || !it->second.retained)
    { SetLastError(ERROR_INVALID_HANDLE); return FALSE; }
    --it->second.retained;
    if (it->second.retained || !it->second.closed) return TRUE;
    registry.erase(it);
    changed.notify_all();
    lock.unlock();
    return CloseHandle(handle);
}
extern "C" int fl_sync_close(void* handle)
{
    Entry entry{};
    {
        std::lock_guard<std::mutex> lock(registryMutex);
        const auto it = registry.find(handle);
        if (it == registry.end() || it->second.closed)
        { SetLastError(ERROR_INVALID_HANDLE); return FALSE; }
        if (it->second.retained)
        {
            it->second.closed = true;
            changed.notify_all();
            return TRUE;
        }
        entry = it->second;
        registry.erase(it);
        changed.notify_all();
    }
    const BOOL closed = CloseHandle(handle);
    if (entry.thread)
    {
        if (!entry.thread->scheduled.load())
        {
            entry.thread->destroy(entry.thread->context);
            Release(entry.thread); // no callback will run
        }
        Release(entry.thread);
    }
    return closed;
}
extern "C" std::uint32_t fl_sync_error() { return GetLastError(); }
extern "C" void* fl_sync_thread(std::size_t stack, std::uint32_t (*run)(void*),
                                 void* context, void (*destroy)(void*), std::uint32_t flags,
                                 std::uint32_t* id)
{
    auto* start = new ThreadStart;
    start->run = run;
    start->context = context;
    start->destroy = destroy;
    start->scheduled.store((flags & CREATE_SUSPENDED) == 0);
    void* handle = CreateThread(nullptr, stack, RunThread, start, flags, id);
    if (!handle) { destroy(context); delete start; return nullptr; }
    return Register(handle, 2, start);
}
extern "C" std::uint32_t fl_sync_resume(void* handle)
{
    std::lock_guard<std::mutex> lock(registryMutex);
    const auto it = registry.find(handle);
    if (it == registry.end() || !it->second.thread)
    {
        SetLastError(ERROR_INVALID_HANDLE);
        return UINT32_MAX;
    }
    auto* start = it->second.thread;
    const bool wasScheduled = start->scheduled.exchange(true);
    const auto result = ResumeThread(handle);
    if (result == UINT32_MAX) { start->scheduled.store(wasScheduled); return result; }
    return wasScheduled ? 0 : 1;
}
extern "C" int fl_sync_priority(void* handle, int priority) { return SetThreadPriority(handle, priority); }
extern "C" std::uint32_t fl_sync_tls_alloc() { return TlsAlloc(); }
extern "C" int fl_sync_tls_free(std::uint32_t slot) { return TlsFree(slot); }
extern "C" void* fl_sync_tls_get(std::uint32_t slot) { return TlsGetValue(slot); }
extern "C" int fl_sync_tls_set(std::uint32_t slot, void* value) { return TlsSetValue(slot, value); }
