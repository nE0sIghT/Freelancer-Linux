#pragma once

#include <cerrno>
#include <cstdarg>
#include <cwchar>
#include <string>

// MSVC wide printf defaults %s/%c to wide arguments, and %S/%C to narrow ones.
// libc uses the ISO rules. Preserve width/precision/position arguments while
// translating only the conversion and length vocabulary at this boundary.
inline std::wstring FlMsvcWideFormat(const wchar_t* format)
{
    std::wstring result;
    for (std::size_t i = 0; format[i];) {
        if (format[i] != L'%') { result += format[i++]; continue; }
        result += format[i++];
        const std::size_t start = i;
        while (format[i] && !std::wcschr(L"diouxXfFeEgGaAcCsSpn%", format[i])) ++i;
        std::wstring prefix(format + start, i - start);
        if (!format[i]) { result += prefix; break; }
        wchar_t conversion = format[i++];
        std::wstring length;
        for (const wchar_t* candidate : {L"I64", L"I32", L"hh", L"ll", L"h", L"l", L"w", L"j", L"z", L"t", L"L", L"I"}) {
            const std::size_t n = std::wcslen(candidate);
            if (prefix.size() >= n && prefix.compare(prefix.size() - n, n, candidate) == 0) {
                length = candidate;
                prefix.resize(prefix.size() - n);
                break;
            }
        }
        if (conversion == L's' || conversion == L'S' || conversion == L'c' || conversion == L'C') {
            const bool wide = length == L"l" || length == L"w" ||
                (length.empty() && (conversion == L's' || conversion == L'c'));
            length = wide ? L"l" : L"";
            if (conversion == L'S') conversion = L's';
            if (conversion == L'C') conversion = L'c';
        } else {
            if (length == L"I64") length = L"ll";
            else if (length == L"I32") length.clear();
            else if (length == L"I") length = L"z";
        }
        result += prefix;
        result += length;
        result += conversion;
    }
    return result;
}

inline int FlMsvcVswprintf(wchar_t* output, std::size_t capacity, const wchar_t* format, va_list args)
{
    if (!output || !capacity || !format) { errno = EINVAL; return -1; }
    output[0] = 0;
    const std::wstring nativeFormat = FlMsvcWideFormat(format);
    const int result = std::vswprintf(output, capacity, nativeFormat.c_str(), args);
    if (result < 0) { output[0] = 0; output[capacity - 1] = 0; }
    return result;
}

template<std::size_t N>
inline int _vswprintf(wchar_t (&output)[N], const wchar_t* format, va_list args)
{
    return FlMsvcVswprintf(output, N, format, args);
}
