#include <windows.h>
#include "linux_port/win32_sync.h"
#include "linux_port/native_primitives.h"
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <dlfcn.h>
#include <thread>

static unsigned checks;
static void require(bool condition, const char* message)
{
    ++checks;
    if (!condition) {
        std::fprintf(stderr, "event leases: FAIL %s\n", message);
        std::exit(1);
    }
}

int main()
{
    using Operation = int (*)(void*);
    auto retain = reinterpret_cast<Operation>(dlsym(RTLD_DEFAULT, "fl_sync_acquire_handle"));
    auto release = reinterpret_cast<Operation>(dlsym(RTLD_DEFAULT, "fl_sync_release_handle"));
    auto isOpen = reinterpret_cast<Operation>(dlsym(RTLD_DEFAULT, "fl_sync_event_open"));
    require(retain && release && isOpen, "native retained-event bridge exports exist");
    require(!retain(nullptr) && !release(nullptr) && !isOpen(nullptr), "reject invalid handles");
    auto mutex = CreateMutexA(nullptr, FALSE, nullptr);
    require(mutex && !retain(mutex) && !isOpen(mutex), "event leases reject mutex handles");
    require(CloseHandle(mutex), "ordinary mutex lifetime preserved");
    auto event = CreateEventA(nullptr, FALSE, FALSE, nullptr);
    require(event && isOpen(event) && retain(event) && retain(event), "retain actual native event twice");
    require(retain(event) && release(event) && isOpen(event), "release open lease preserves public event");
    require(SetEvent(event) && WaitForSingleObject(event, 0) == WAIT_OBJECT_0 &&
            WaitForSingleObject(event, 0) == WAIT_TIMEOUT, "preserve auto-reset consumption");
    require(CloseHandle(event), "close public event while callbacks retain storage");
    require(!isOpen(event) && !retain(event) && fl_sync_kind(event) == 0,
            "closed retained event is publicly invalid");
    require(!SetEvent(event) && !ResetEvent(event) &&
            WaitForSingleObject(event, 0) == WAIT_FAILED && !CloseHandle(event),
            "public operations reject closed retained event");
    for (unsigned i = 0; i != 256; ++i) {
        auto other = CreateEventA(nullptr, FALSE, FALSE, nullptr);
        require(other && other != event, "retain prevents handle-address reuse");
        require(!fl_sync_set(event) && WaitForSingleObject(other, 0) == WAIT_TIMEOUT,
                "stale callback cannot signal a new event");
        require(CloseHandle(other), "release independent event");
    }
    require(release(event) && !isOpen(event) && release(event), "release both closed event leases");
    require(!release(event), "reject duplicate lease release");

    for (unsigned iteration = 0; iteration != 64; ++iteration) {
        event = CreateEventA(nullptr, FALSE, FALSE, nullptr);
        require(event && retain(event), "retain event for concurrent callback");
        std::atomic<bool> started{false}, closed{false};
        std::thread callback([&] {
            if (!fl_sync_set(event)) std::abort();
            started.store(true);
            while (!closed.load()) fl_sync_set(event);
            for (unsigned i = 0; i != 1000; ++i)
                if (fl_sync_set(event)) std::abort();
            if (!release(event)) std::abort();
        });
        while (!started.load()) std::this_thread::yield();
        require(CloseHandle(event), "close event concurrently with callback");
        closed.store(true);
        callback.join();
    }
    std::printf("Actual native retained-event contracts: %u checks passed\n", checks);
}
