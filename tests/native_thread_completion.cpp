#include "linux_port/windows.h"
#include <atomic>
#include <chrono>
#include <cstdio>
#include <thread>

struct State { std::atomic<bool> cleanup{false}; };
struct ThreadCleanup {
    State* state{};
    ~ThreadCleanup() {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        state->cleanup.store(true);
    }
};
static DWORD WINAPI worker(void* argument)
{
    thread_local ThreadCleanup cleanup;
    cleanup.state = static_cast<State*>(argument);
    return 17;
}
int main()
{
    State state;
    HANDLE thread = CreateThread(nullptr, 0, worker, &state, 0, nullptr);
    if (!thread) { std::puts("FAIL actual thread creation"); return 1; }
    if (WaitForSingleObject(thread, 2000) != WAIT_OBJECT_0) {
        std::puts("FAIL actual thread wait"); return 1;
    }
    if (!state.cleanup.load()) {
        std::puts("FAIL thread wait returned before thread-local cleanup"); return 1;
    }
    if (!CloseHandle(thread)) { std::puts("FAIL ordinary thread close"); return 1; }
    std::puts("OK actual thread cleanup completes before successful wait");
}
