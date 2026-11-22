#pragma once
#include <cerrno>
#include <cctype>
#include <climits>
#include <cstddef>

#ifndef _NLSCMPERROR
#define _NLSCMPERROR INT_MAX
#endif

// Byte-counted comparison, including embedded NUL bytes. The native C locale
// supplies byte case folding; no MSVC invalid-parameter handler is installed.
inline int _memicmp(const void* left, const void* right, std::size_t count)
{
    if (!left || !right) { errno = EINVAL; return _NLSCMPERROR; }
    const auto* a = static_cast<const unsigned char*>(left);
    const auto* b = static_cast<const unsigned char*>(right);
    for (std::size_t i = 0; i < count; ++i)
    {
        const int lowerA = std::tolower(a[i]);
        const int lowerB = std::tolower(b[i]);
        if (lowerA != lowerB) return lowerA - lowerB;
    }
    return 0;
}
