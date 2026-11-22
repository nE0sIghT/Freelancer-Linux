#include "linux_port/win32_compat.h"
#include <cerrno>
#include <limits>
#include <map>
#include <mutex>
#include <sys/mman.h>
#include <unistd.h>

namespace
{
    std::mutex regionMutex;
    std::map<std::uintptr_t, std::size_t> regions;
    constexpr DWORD Decommit = 0x4000;
    int Protection(DWORD value)
    {
        switch (value)
        {
        case 1: return PROT_NONE;
        case 2: return PROT_READ;
        case 4: return PROT_READ | PROT_WRITE;
        case 0x10: return PROT_EXEC;
        case 0x20: return PROT_READ | PROT_EXEC;
        case 0x40: return PROT_READ | PROT_WRITE | PROT_EXEC;
        default: return -1;
        }
    }
    bool Contains(std::uintptr_t address, std::size_t size)
    {
        auto it = regions.upper_bound(address);
        if (it == regions.begin()) return false;
        --it;
        const auto offset = address - it->first;
        return offset <= it->second && size <= it->second - offset;
    }
}

LPVOID VirtualAlloc(LPVOID address, SIZE_T bytes, DWORD allocation, DWORD protect)
{
    const auto page = static_cast<std::size_t>(::sysconf(_SC_PAGESIZE));
    if (!bytes || bytes > std::numeric_limits<std::size_t>::max() - (page - 1) ||
        !(allocation & (MEM_COMMIT | MEM_RESERVE)) ||
        (allocation & ~(MEM_COMMIT | MEM_RESERVE)) || Protection(protect) < 0)
    { SetLastError(87); return nullptr; }
    const auto size = (bytes + page - 1) & ~(page - 1);
    std::lock_guard<std::mutex> lock(regionMutex);
    if (address && !(allocation & MEM_RESERVE))
    {
        if (!Contains(reinterpret_cast<std::uintptr_t>(address), size) ||
            ::mprotect(address, size, Protection(protect)) != 0)
        { SetLastError(487); return nullptr; }
        return address;
    }
    int flags = MAP_PRIVATE | MAP_ANONYMOUS;
    if (address) flags |= MAP_FIXED_NOREPLACE;
    void* region = ::mmap(address, size, allocation & MEM_COMMIT ? Protection(protect) : PROT_NONE,
                          flags, -1, 0);
    if (region == MAP_FAILED) { SetLastError(errno == EEXIST ? 487 : 8); return nullptr; }
    regions.emplace(reinterpret_cast<std::uintptr_t>(region), size);
    return region;
}

BOOL VirtualFree(LPVOID address, SIZE_T size, DWORD operation)
{
    std::lock_guard<std::mutex> lock(regionMutex);
    const auto base = reinterpret_cast<std::uintptr_t>(address);
    if (operation == MEM_RELEASE && size == 0)
    {
        const auto it = regions.find(base);
        if (it == regions.end()) { SetLastError(487); return FALSE; }
        if (::munmap(address, it->second) != 0) { SetLastError(87); return FALSE; }
        regions.erase(it);
        return TRUE;
    }
    if (operation == Decommit && size && Contains(base, size))
    {
        if (::mprotect(address, size, PROT_NONE) == 0 && ::madvise(address, size, MADV_DONTNEED) == 0)
            return TRUE;
    }
    SetLastError(87);
    return FALSE;
}
