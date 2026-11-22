#include "linux_port/win32_compat.h"
#include "linux_port/win32_time.h"

#include <cerrno>
#include <cstring>
#include <limits>
#include <new>
#include <pwd.h>
#include <unistd.h>
#include <vector>
#include <ctime>

namespace
{
    int FormatCalendar(unsigned locale, unsigned flags, const SYSTEMTIME* input,
                       const char* pattern, char* output, int capacity, bool date)
    {
        // The game requests default-locale short dates and 24-hour times without seconds.
        if (pattern || (locale != 0 && locale != 0x400 && locale != 0x800) ||
            (date ? flags != 1 : flags != 0xe)) { SetLastError(50); return 0; }
        if (capacity < 0 || (!output && capacity)) { SetLastError(87); return 0; }
        SYSTEMTIME now{};
        if (!input) { GetLocalTime(&now); input = &now; }
        FILETIME checked{};
        if (!SystemTimeToFileTime(input, &checked)) return 0;
        std::tm calendar{};
        calendar.tm_year = input->wYear - 1900;
        calendar.tm_mon = input->wMonth - 1;
        calendar.tm_mday = input->wDay;
        calendar.tm_hour = input->wHour;
        calendar.tm_min = input->wMinute;
        calendar.tm_sec = input->wSecond;
        char text[128];
        const std::size_t count = std::strftime(text, sizeof(text), date ? "%x" : "%H:%M", &calendar);
        if (!count) { SetLastError(122); return 0; }
        const int needed = static_cast<int>(count + 1);
        if (!capacity) return needed;
        if (capacity < needed) { SetLastError(122); return 0; }
        std::memcpy(output, text, count + 1);
        return needed;
    }
}

int GetTimeFormatA(unsigned locale, unsigned flags, const SYSTEMTIME* input,
                   const char* pattern, char* output, int capacity)
{
    return FormatCalendar(locale, flags, input, pattern, output, capacity, false);
}

int GetDateFormatA(unsigned locale, unsigned flags, const SYSTEMTIME* input,
                   const char* pattern, char* output, int capacity)
{
    return FormatCalendar(locale, flags, input, pattern, output, capacity, true);
}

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
