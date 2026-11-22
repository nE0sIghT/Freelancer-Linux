#include "linux_port/win32_compat.h"

#include <cerrno>
#include <cstring>
#include <limits>
#include <new>
#include <pwd.h>
#include <unistd.h>
#include <vector>

// The native identity is the effective POSIX user, independent of mutable USER/LOGNAME.
// Windows thread impersonation has no counterpart in this native backend.
BOOL GetUserNameA(char* buffer, DWORD* size)
{
    if (!size) { SetLastError(87); return FALSE; }
    try {
        std::vector<char> storage(16384);
        passwd entry{};
        passwd* result = nullptr;
        int status;
        while ((status = getpwuid_r(geteuid(), &entry, storage.data(), storage.size(), &result)) == ERANGE) {
            if (storage.size() > storage.max_size() / 2) { SetLastError(8); return FALSE; }
            storage.resize(storage.size() * 2);
        }
        if (status != 0 || !result || !entry.pw_name) { SetLastError(1317); return FALSE; }
        const std::size_t needed = std::strlen(entry.pw_name) + 1;
        if (needed > std::numeric_limits<DWORD>::max()) { SetLastError(8); return FALSE; }
        const DWORD capacity = *size;
        *size = static_cast<DWORD>(needed);
        if (capacity < needed) { SetLastError(122); return FALSE; }
        if (!buffer) { SetLastError(87); return FALSE; }
        std::memcpy(buffer, entry.pw_name, needed);
        return TRUE;
    } catch (const std::bad_alloc&) {
        SetLastError(8);
        return FALSE;
    }
}
