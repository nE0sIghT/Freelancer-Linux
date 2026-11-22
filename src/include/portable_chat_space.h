#pragma once

#include <string>

// Retail chat uses narrow C-locale whitespace below U+0100 and Windows NLS
// classification above it. Freeze the measured Windows 10 19045 set on Linux,
// including U+180E; libc's current Unicode whitespace set differs from retail.
namespace PortableChat
{
    inline std::wstring SpaceClass()
    {
        std::wstring result = L"[\x09-\x0d \x1680\x180e";
        for (wchar_t code = 0x2000; code <= 0x200a; ++code) result.push_back(code);
        result += L"\x2028\x2029\x202f\x205f\x3000]";
        return result;
    }
}
