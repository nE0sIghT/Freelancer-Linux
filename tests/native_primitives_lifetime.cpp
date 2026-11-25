#include "linux_port/windows.h"
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <thread>

static void require(bool ok, const char* why) {
    if (!ok) { std::fprintf(stderr, "native primitives: %s\n", why); std::exit(1); }
}
struct State {
    HANDLE mutex{}, entered{}, release{};
    std::atomic<DWORD> id{};
    std::atomic<bool> cleaned{false}, ran{false};
};
struct Cleanup {
    State* state{};
    ~Cleanup() {
        require(SetEvent(state->entered), "TLS destructor signals its entry");
        require(WaitForSingleObject(state->release, 2000) == WAIT_OBJECT_0, "TLS destructor released");
        state->cleaned = true;
    }
};
static DWORD WINAPI owner(void* value) {
    auto* state = static_cast<State*>(value);
    thread_local Cleanup cleanup;
    cleanup.state = state;
    state->id = GetCurrentThreadId();
    require(WaitForSingleObject(state->mutex, 1000) == WAIT_OBJECT_0, "worker acquires mutex");
    return 0;
}
static DWORD WINAPI pending(void* value) {
    static_cast<State*>(value)->ran = true;
    return 0;
}
static void exited(DWORD id) {
    const auto path = std::filesystem::path("/proc/self/task") / std::to_string(id);
    for (unsigned i = 0; i != 200 && std::filesystem::exists(path); ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    require(!std::filesystem::exists(path), "native thread is fully gone");
}
int main(int argc, char** argv) {
    const bool checkId = argc == 1 || std::string(argv[1]) != "abandonment";
    State state;
    state.mutex = CreateMutexA(nullptr, FALSE, nullptr);
    state.entered = CreateEventA(nullptr, TRUE, FALSE, nullptr);
    state.release = CreateEventA(nullptr, TRUE, FALSE, nullptr);
    auto event = CreateEventA(nullptr, FALSE, FALSE, nullptr);
    require(state.mutex && state.entered && state.release && event, "native objects created");
    DWORD id = 0;
    auto thread = CreateThread(nullptr, 4096, owner, &state, 0, &id);
    require(thread && WaitForSingleObject(state.entered, 2000) == WAIT_OBJECT_0, "actual TLS cleanup entered");
    if (checkId) require(id == state.id.load(), "CreateThread ID equals GetCurrentThreadId in callback");
    require(WaitForSingleObject(thread, 0) == WAIT_TIMEOUT && !state.cleaned,
            "thread remains unsignaled during TLS cleanup");
    require(WaitForSingleObject(state.mutex, 0) == WAIT_TIMEOUT, "TLS owner still owns mutex");
    require(SetEvent(state.release) && WaitForSingleObject(thread, 2000) == WAIT_OBJECT_0 && state.cleaned,
            "thread wait includes completed TLS cleanup");
    HANDLE both[]{state.mutex, event};
    require(WaitForMultipleObjects(2, both, TRUE, 0) == WAIT_TIMEOUT, "incomplete WaitAll does not acquire mutex");
    require(WaitForSingleObject(state.mutex, 0) == WAIT_ABANDONED,
            "failed WaitAll preserves abandoned mutex indication");
    require(ReleaseMutex(state.mutex), "release recovered mutex");
    require(SetEvent(event) && WaitForMultipleObjects(2, both, TRUE, 1000) == WAIT_OBJECT_0,
            "WaitAll atomically acquires recovered mutex and event");
    require(WaitForSingleObject(event, 0) == WAIT_TIMEOUT, "successful WaitAll consumes auto-reset event once");
    require(ReleaseMutex(state.mutex) && CloseHandle(thread), "ordinary released ownership");
    if (checkId) exited(id);
    for (auto handle : {state.mutex, state.entered, state.release, event}) require(CloseHandle(handle), "close native object");

    if (checkId) {
        auto suspended = CreateThread(nullptr, 0, pending, &state, CREATE_SUSPENDED, &id);
        require(suspended && WaitForSingleObject(suspended, 0) == WAIT_TIMEOUT && !state.ran,
                "suspended callback has not run");
        require(CloseHandle(suspended) && !state.ran, "close-before-resume releases pending callback");
        exited(id);
    }
    std::puts("native thread identity, TLS completion and atomic wait contracts passed");
}
