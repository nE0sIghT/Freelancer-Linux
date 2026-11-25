#include "linux_port/native_primitives.h"
#include <algorithm>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <limits>
#include <memory>
#include <mutex>
#include <pthread.h>
#include <sys/random.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace {
constexpr std::uint32_t Object = 0, Abandoned = 0x80, Timeout = 258;
constexpr std::uint32_t Failed = 0xffffffffu, Infinite = 0xffffffffu;
thread_local std::uint32_t lastError;
std::mutex registryMutex;
std::condition_variable changed;
struct Owner;
struct State {
    explicit State(int type) : kind(type) {}
    int kind;
    bool closed = false, manual = false, signaled = false;
    unsigned retained = 0, recursion = 0;
    Owner* owner = nullptr;
    bool abandoned = false;
    pthread_t thread{};
    bool suspended = false, cancelled = false, joined = false, idReady = false;
    std::uint32_t id = 0;
    int baseNice = 0;
};
std::unordered_map<void*, std::shared_ptr<State>> registry;
struct Owner { std::vector<std::shared_ptr<State>> mutexes; };
pthread_key_t ownerKey;
pthread_once_t ownerOnce = PTHREAD_ONCE_INIT;
int ownerKeyError;

void destroyOwner(void* value) {
    std::unique_ptr<Owner> owner(static_cast<Owner*>(value));
    if (!owner) return;
    std::lock_guard<std::mutex> lock(registryMutex);
    for (const auto& state : owner->mutexes) {
        state->owner = nullptr;
        state->recursion = 0;
        state->abandoned = true;
    }
    changed.notify_all();
}
void createOwnerKey() { ownerKeyError = pthread_key_create(&ownerKey, destroyOwner); }
void cleanupMainOwner() {
    void* owner = pthread_getspecific(ownerKey);
    pthread_setspecific(ownerKey, nullptr);
    destroyOwner(owner);
}
Owner* currentOwner() {
    pthread_once(&ownerOnce, createOwnerKey);
    if (ownerKeyError) { lastError = 8; return nullptr; }
    auto* owner = static_cast<Owner*>(pthread_getspecific(ownerKey));
    if (!owner) {
        auto value = std::make_unique<Owner>();
        if (pthread_setspecific(ownerKey, value.get())) { lastError = 8; return nullptr; }
        owner = value.release();
        // glibc runs C++ TLS destructors before pthread-key destructors. The main
        // thread uses exit handlers instead; register after backend construction.
        if (::syscall(SYS_gettid) == ::getpid()) std::atexit(cleanupMainOwner);
    }
    return owner;
}
std::shared_ptr<State> find(void* handle, int kind = 0) {
    auto it = registry.find(handle);
    if (it == registry.end() || it->second->closed || (kind && it->second->kind != kind)) {
        lastError = 6;
        return {};
    }
    return it->second;
}
void* insert(const std::shared_ptr<State>& state) {
    registry.emplace(state.get(), state);
    return state.get();
}
bool threadReady(State& state) {
    if (state.joined) return true;
    const int error = pthread_tryjoin_np(state.thread, nullptr);
    if (!error) { state.joined = true; return true; }
    if (error != EBUSY) lastError = 6;
    return false;
}
bool ready(State& state, Owner* owner) {
    if (state.kind == 1) return state.signaled;
    if (state.kind == 2) return threadReady(state);
    return !state.owner || state.owner == owner;
}
void consume(const std::shared_ptr<State>& state, Owner* owner) {
    if (state->kind == 1 && !state->manual) state->signaled = false;
    if (state->kind == 3) {
        if (!state->owner) { owner->mutexes.push_back(state); state->owner = owner; }
        ++state->recursion;
        state->abandoned = false;
    }
}
struct Start {
    std::shared_ptr<State> state;
    std::uint32_t (*run)(void*);
    void* context;
    void (*destroy)(void*);
    ~Start() { destroy(context); }
};
void* runThread(void* pointer) {
    std::unique_ptr<Start> start(static_cast<Start*>(pointer));
    const auto state = start->state;
    bool cancelled;
    {
        std::unique_lock<std::mutex> lock(registryMutex);
        state->id = static_cast<std::uint32_t>(::syscall(SYS_gettid));
        state->idReady = true;
        changed.notify_all();
        changed.wait(lock, [&] { return !state->suspended || state->cancelled; });
        cancelled = state->cancelled;
    }
    if (!cancelled) start->run(start->context);
    // Successful waits use pthread_tryjoin_np, after all C++/pthread TLS cleanup.
    changed.notify_all();
    return nullptr;
}
std::mutex tlsMutex;
std::unordered_set<pthread_key_t> tlsKeys;
}

extern "C" void* fl_sync_event(int manual, int initial, const char* name) {
    if (name && *name) { lastError = 50; return nullptr; }
    auto state = std::make_shared<State>(1);
    state->manual = manual != 0; state->signaled = initial != 0;
    std::lock_guard<std::mutex> lock(registryMutex);
    return insert(state);
}
extern "C" int fl_sync_set(void* handle) {
    std::lock_guard<std::mutex> lock(registryMutex);
    auto state = find(handle, 1); if (!state) return 0;
    state->signaled = true; changed.notify_all(); return 1;
}
extern "C" int fl_sync_reset(void* handle) {
    std::lock_guard<std::mutex> lock(registryMutex);
    auto state = find(handle, 1); if (!state) return 0;
    state->signaled = false; return 1;
}
extern "C" void* fl_sync_mutex(int initial, const char* name) {
    if (name && *name) { lastError = 50; return nullptr; }
    auto state = std::make_shared<State>(3);
    Owner* owner = initial ? currentOwner() : nullptr;
    if (initial && !owner) return nullptr;
    std::lock_guard<std::mutex> lock(registryMutex);
    if (initial) consume(state, owner);
    return insert(state);
}
extern "C" int fl_sync_release_mutex(void* handle) {
    auto* owner = currentOwner(); if (!owner) return 0;
    std::lock_guard<std::mutex> lock(registryMutex);
    auto state = find(handle, 3); if (!state) return 0;
    if (state->owner != owner) { lastError = 288; return 0; }
    if (--state->recursion == 0) {
        auto& owned = owner->mutexes;
        owned.erase(std::find(owned.begin(), owned.end(), state));
        state->owner = nullptr;
        changed.notify_all();
    }
    return 1;
}
extern "C" std::uint32_t fl_sync_wait(std::uint32_t count, void* const* handles,
                                      int all, std::uint32_t timeout) {
    if (!handles || !count || count > 64) { lastError = 87; return Failed; }
    for (std::uint32_t i = 0; i < count; ++i)
        for (std::uint32_t j = 0; j < i; ++j)
            if (handles[i] == handles[j]) { lastError = 87; return Failed; }
    auto* owner = currentOwner(); if (!owner) return Failed;
    std::unique_lock<std::mutex> lock(registryMutex);
    std::vector<std::shared_ptr<State>> states;
    for (std::uint32_t i = 0; i < count; ++i) {
        auto state = find(handles[i]); if (!state) return Failed;
        states.push_back(std::move(state));
    }
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout);
    for (;;) {
        bool allReady = true, abandoned = false;
        for (std::uint32_t i = 0; i < count; ++i) {
            if (states[i]->closed) { lastError = 6; return Failed; }
            const bool available = ready(*states[i], owner);
            allReady = allReady && available;
            if (!all && available) {
                const bool wasAbandoned = states[i]->abandoned;
                consume(states[i], owner);
                return (wasAbandoned ? Abandoned : Object) + i;
            }
            abandoned = abandoned || states[i]->abandoned;
        }
        if (all && allReady) {
            for (const auto& state : states) consume(state, owner);
            return abandoned ? Abandoned : Object;
        }
        const auto now = std::chrono::steady_clock::now();
        if (timeout != Infinite && now >= deadline) return Timeout;
        // Native pthread completion includes TLS destructors; a short poll only
        // supplements event/mutex notifications while a joinable thread exits.
        const auto next = now + std::chrono::milliseconds(1);
        changed.wait_until(lock, timeout == Infinite ? next : std::min(next, deadline));
    }
}
extern "C" int fl_sync_kind(void* handle) {
    std::lock_guard<std::mutex> lock(registryMutex);
    auto state = find(handle); return state ? state->kind : 0;
}
extern "C" int fl_sync_event_open(void* handle) {
    std::lock_guard<std::mutex> lock(registryMutex);
    return bool(find(handle, 1));
}
extern "C" int fl_sync_acquire_handle(void* handle) {
    std::lock_guard<std::mutex> lock(registryMutex);
    auto state = find(handle, 1); if (!state) return 0;
    if (state->retained == std::numeric_limits<unsigned>::max()) { lastError = 8; return 0; }
    ++state->retained; return 1;
}
extern "C" int fl_sync_release_handle(void* handle) {
    std::lock_guard<std::mutex> lock(registryMutex);
    auto it = registry.find(handle);
    if (it == registry.end() || it->second->kind != 1 || !it->second->retained) {
        lastError = 6; return 0;
    }
    if (--it->second->retained == 0 && it->second->closed) registry.erase(it);
    return 1;
}
extern "C" int fl_sync_close(void* handle) {
    std::unique_lock<std::mutex> lock(registryMutex);
    auto state = find(handle); if (!state) return 0;
    state->closed = true;
    if (!state->retained) registry.erase(handle);
    changed.notify_all();
    if (state->kind == 2 && !state->joined) {
        if (state->suspended) {
            state->cancelled = true;
            state->suspended = false;
            changed.notify_all();
            lock.unlock();
            pthread_join(state->thread, nullptr);
        } else {
            pthread_detach(state->thread);
        }
    }
    return 1;
}
extern "C" std::uint32_t fl_sync_error() { return lastError; }
extern "C" void* fl_sync_thread(std::size_t, std::uint32_t (*run)(void*), void* context,
                                 void (*destroy)(void*), std::uint32_t flags,
                                 std::uint32_t* id) {
    if (flags & ~4u) { destroy(context); lastError = 87; return nullptr; }
    auto state = std::make_shared<State>(2);
    state->suspended = (flags & 4) != 0;
    state->baseNice = getpriority(PRIO_PROCESS, 0);
    auto start = std::make_unique<Start>();
    start->state = state; start->run = run; start->context = context; start->destroy = destroy;
    std::unique_lock<std::mutex> lock(registryMutex);
    void* handle = insert(state);
    // Use the pthread default reservation. Win32's small initial commit hint
    // does not describe a fixed POSIX stack (SoundStreamer requests 4 KiB).
    const int error = pthread_create(&state->thread, nullptr, runThread, start.get());
    if (error) { registry.erase(handle); lastError = 8; return nullptr; }
    start.release();
    changed.wait(lock, [&] { return state->idReady; });
    if (id) *id = state->id;
    return handle;
}
extern "C" std::uint32_t fl_sync_resume(void* handle) {
    std::lock_guard<std::mutex> lock(registryMutex);
    auto state = find(handle, 2); if (!state) return Failed;
    const bool previous = state->suspended;
    state->suspended = false; changed.notify_all(); return previous ? 1 : 0;
}
extern "C" int fl_sync_priority(void* handle, int priority) {
    std::lock_guard<std::mutex> lock(registryMutex);
    auto state = find(handle, 2); if (!state || state->joined) { lastError = 6; return 0; }
    if (priority != -15 && priority != -2 && priority != -1 && priority != 0 &&
        priority != 1 && priority != 2 && priority != 15) { lastError = 87; return 0; }
    const int delta = priority == -15 ? 19 : priority == 15 ? -15 : -priority;
    if (setpriority(PRIO_PROCESS, state->id, std::clamp(state->baseNice + delta, -20, 19))) {
        lastError = errno == EACCES || errno == EPERM ? 5 : 87; return 0;
    }
    return 1;
}
extern "C" std::uint32_t fl_sync_tls_alloc() {
    std::lock_guard<std::mutex> lock(tlsMutex);
    pthread_key_t key;
    if (pthread_key_create(&key, nullptr)) { lastError = 8; return Failed; }
    tlsKeys.insert(key); return key;
}
extern "C" int fl_sync_tls_free(std::uint32_t slot) {
    std::lock_guard<std::mutex> lock(tlsMutex);
    if (!tlsKeys.erase(slot)) { lastError = 87; return 0; }
    pthread_key_delete(slot); return 1;
}
extern "C" void* fl_sync_tls_get(std::uint32_t slot) {
    std::lock_guard<std::mutex> lock(tlsMutex);
    if (!tlsKeys.count(slot)) { lastError = 87; return nullptr; }
    lastError = 0; return pthread_getspecific(slot);
}
extern "C" int fl_sync_tls_set(std::uint32_t slot, void* value) {
    std::lock_guard<std::mutex> lock(tlsMutex);
    if (!tlsKeys.count(slot) || pthread_setspecific(slot, value)) { lastError = 87; return 0; }
    return 1;
}
extern "C" std::uint32_t fl_uuid_create(void* value) {
    if (!value) return 87;
    struct Uuid { std::uint32_t a; std::uint16_t b, c; unsigned char d[8]; } uuid{};
    static_assert(sizeof(uuid) == 16);
    std::size_t filled = 0;
    while (filled != sizeof(uuid)) {
        const auto bytes = getrandom(reinterpret_cast<char*>(&uuid) + filled, sizeof(uuid) - filled, 0);
        if (bytes < 0 && errno == EINTR) continue;
        if (bytes <= 0) return 1721;
        filled += bytes;
    }
    uuid.c = (uuid.c & 0x0fff) | 0x4000;
    uuid.d[0] = (uuid.d[0] & 0x3f) | 0x80;
    std::memcpy(value, &uuid, sizeof(uuid)); return 0;
}
extern "C" void fl_system_time(void* value, int local) {
    struct Calendar { std::uint16_t year, month, weekday, day, hour, minute, second, millis; } fields{};
    static_assert(sizeof(fields) == 16);
    timespec now{}; tm time{};
    clock_gettime(CLOCK_REALTIME, &now);
    if (local) localtime_r(&now.tv_sec, &time); else gmtime_r(&now.tv_sec, &time);
    fields.year = time.tm_year + 1900; fields.month = time.tm_mon + 1;
    fields.weekday = time.tm_wday; fields.day = time.tm_mday;
    fields.hour = time.tm_hour; fields.minute = time.tm_min; fields.second = time.tm_sec;
    fields.millis = now.tv_nsec / 1000000;
    std::memcpy(value, &fields, sizeof(fields));
}
