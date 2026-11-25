#include "linux_port/windows.h"
#include <atomic>
#include <chrono>
#include <cstdio>
#include <thread>

struct State { HANDLE mutex{}; std::atomic<bool> done{false}; };
struct Cleanup {
    State* state{};
    ~Cleanup() {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        if (WaitForSingleObject(state->mutex, 1000) == WAIT_OBJECT_0) {
            state->done.store(ReleaseMutex(state->mutex) != FALSE);
        }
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
    state.mutex = CreateMutexA(nullptr, FALSE, nullptr);
    if (!state.mutex) return 1;
    HANDLE thread = CreateThread(nullptr, 0, worker, &state, 0, nullptr);
    if (!thread) return 1;
    HANDLE handles[]{state.mutex, thread};
    if (WaitForMultipleObjects(2, handles, TRUE, 2000) != WAIT_OBJECT_0) return 1;
    if (!state.done.load()) return 1;
    if (!ReleaseMutex(state.mutex) || !CloseHandle(thread) || !CloseHandle(state.mutex)) return 1;
    std::puts("OK WaitAll leaves cleanup mutex available until the thread terminates");
}
