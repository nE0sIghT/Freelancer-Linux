#pragma once

// Native Linux adapters for the used Win32 CRT calls. Windows long values remain
// 32-bit; negative _itoa values use unsigned bits except in base 10. Invalid radix
// or null buffer returns nullptr/EINVAL without touching the buffer. Ownership of
// _strdup matches POSIX malloc/free. No general CRT emulation is provided.
// API reference: https://learn.microsoft.com/en-us/cpp/c-runtime-library/reference/itoa-itow
// Sign reference: https://learn.microsoft.com/en-us/cpp/c-runtime-library/reference/copysign-copysignf-copysignl-copysign-copysignf-copysignl

#include <cerrno>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace linux_port_crt
{
namespace detail
{
    // Write `digits` digits (already computed, most-significant first,
    // NUL-terminated) into out; returns the number of characters written
    // including the NUL terminator.
    // The value is a raw 32-bit pattern; no sign handling here.
    constexpr char Digits[] = "0123456789abcdefghijklmnopqrstuvwxyz";

    inline int EmitDigitsRaw(std::uint32_t value, int radix, char* out)
    {
        char rev[32];
        int n = 0;
        const std::uint32_t r = static_cast<std::uint32_t>(radix);
        do
        {
            rev[n++] = Digits[value % r];
            value /= r;
        } while (value != 0u);
        for (int i = 0; i < n; ++i)
            out[i] = rev[n - 1 - i];
        out[n] = '\0';
        return n + 1;
    }
} // namespace detail

// char* _itoa(int value, char* buffer, int radix) -- MSVC semantics above:
// sign only in radix 10; other radices use the unsigned bit pattern.
inline char* _itoa(int value, char* buffer, int radix)
{
    if (buffer == nullptr || radix < 2 || radix > 36)
    {
        errno = EINVAL; // per the CRT _itoa_s error table
        return nullptr; // documented failure policy; buffer untouched
    }
    const std::int32_t v = static_cast<std::int32_t>(value);
    if (radix == 10 && v < 0)
    {
        buffer[0] = '-';
        // unsigned wrap: -0x80000000 stays 0x80000000 magnitude = 2147483648.
        const std::uint32_t magnitude = static_cast<std::uint32_t>(0u - static_cast<std::uint32_t>(v));
        detail::EmitDigitsRaw(magnitude, radix, buffer + 1);
    }
    else
    {
        detail::EmitDigitsRaw(static_cast<std::uint32_t>(value), radix, buffer);
    }
    return buffer;
}

// char* _ultoa(unsigned long value, char* buffer, int radix) -- the parameter
// is masked to the Win32 32-bit unsigned-long width (see notes).
inline char* _ultoa(unsigned long value, char* buffer, int radix)
{
    if (buffer == nullptr || radix < 2 || radix > 36)
    {
        errno = EINVAL;
        return nullptr;
    }
    detail::EmitDigitsRaw(static_cast<std::uint32_t>(value), radix, buffer);
    return buffer;
}

// char* _strdup(const char* s) -- native libc strdup (POSIX; declared by
// glibc <cstring>/<string.h>). Returned pointer is malloc-heap: free() releases
// it, matching ivp_active_value.cpp:56-63. Null in => null out (matches the
// existing facade behavior and the retail null-safe wrapper at ivp_active_value
// FUN_06356920 noted in that file); libc strdup(NULL) would dereference.
// On non-libc hosts replace the ::strdup call with the malloc+copy body.
inline char* _strdup(const char* s)
{
    if (s == nullptr)
        return nullptr;
    return strdup(s); // libc; malloc-compatible
}

// double _copysign(double x, double y) -- "magnitude of x, sign of y"
// (MSVC reference). Implemented via std::copysign (<cmath>), which specifies
// exactly this sign-bit operation, including signed zeros and NaN: copysign
// copies the sign bit, so copysign(1.0, -0.0) is -1.0 and copysign(x, nan)
// takes the NaN's own sign. No float overload is provided -- the MSVC
// underscored intrinsic is double-only (the docs' C++ overload set applies to
// the ununderscored copysign), and common_pathfind.cpp's float arguments
// promote to double exactly as on MSVC, with the sites' static_cast<float>
// converting the result back. Bit-equivalence of float->double->copysign->float
// is exact because the sign/magnitude bits are identical across the widths.
inline double _copysign(double x, double y)
{
    return std::copysign(x, y);
}
} // namespace linux_port_crt

// Global drop-in names for the unqualified call-site spellings.
using linux_port_crt::_itoa;
using linux_port_crt::_ultoa;
using linux_port_crt::_strdup;
using linux_port_crt::_copysign;
