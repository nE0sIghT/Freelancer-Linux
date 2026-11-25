#include "linux_port/windows.h"
#include <atomic>
#include <chrono>
#include <cstdio>
#include <thread>

struct State { HANDLE event{}; std::atomic<bool> done{false}; };
struct Cleanup {
    State* state{};
    ~Cleanup() {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        SetEvent(state->event);
        state->done.store(true);
    }
};
static DWORD WINAPI worker(void* argument)
{
    thread_local Cleanup cleanup;
    cleanup.state = static_cast<State*>(argument);
    return 0;
}
int main()
{
    State state;
    state.event = CreateEventA(nullptr, TRUE, FALSE, nullptr);
    if (!state.event) return 1;
    HANDLE thread = CreateThread(nullptr, 0, worker, &state, 0, nullptr);
    if (!thread || WaitForSingleObject(thread, 2000) != WAIT_OBJECT_0) return 1;
    if (!state.done.load() || WaitForSingleObject(state.event, 0) != WAIT_OBJECT_0) return 1;
    if (!CloseHandle(thread) || !CloseHandle(state.event)) return 1;
    std::puts("OK thread-local cleanup can signal an actual event before wait returns");
}
