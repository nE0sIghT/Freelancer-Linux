#pragma once

#include <cstddef>
#include <cstdint>

// WinPR types stay in its implementation TU: they differ from the engine's
// native facade (notably WCHAR and the i386 callback calling convention).
extern "C"
{
    void* fl_sync_event(int manualReset, int initialState, const char* name);
    int fl_sync_set(void* handle);
    int fl_sync_reset(void* handle);
    void* fl_sync_mutex(int initialOwner, const char* name);
    int fl_sync_release_mutex(void* handle);
    std::uint32_t fl_sync_wait(std::uint32_t count, void* const* handles,
                              int waitAll, std::uint32_t timeout);
    int fl_sync_kind(void* handle);
    int fl_sync_close(void* handle);
    // Internal event leases prevent storage/address reuse during queued callbacks.
    // Close still invalidates all public operations immediately. Leases apply
    // only to events; every successful acquire must have one matching release.
    int fl_sync_event_open(void* handle);
    int fl_sync_acquire_handle(void* handle);
    int fl_sync_release_handle(void* handle);
    std::uint32_t fl_sync_error();
    void* fl_sync_thread(std::size_t stackSize, std::uint32_t (*run)(void*),
                         void* context, void (*destroy)(void*), std::uint32_t flags,
                         std::uint32_t* id);
    std::uint32_t fl_sync_resume(void* handle);
    int fl_sync_priority(void* handle, int priority);
    std::uint32_t fl_sync_tls_alloc();
    int fl_sync_tls_free(std::uint32_t slot);
    void* fl_sync_tls_get(std::uint32_t slot);
    int fl_sync_tls_set(std::uint32_t slot, void* value);
    std::uint32_t fl_uuid_create(void* value);
    void fl_system_time(void* value, int local);
}
