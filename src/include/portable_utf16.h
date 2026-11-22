#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

// Native wchar_t remains compatible with libc. Boundary strings are UTF-16 code
// units, with explicit little-endian byte access independent of alignment.
// Isolated surrogate units are preserved, matching a 16-bit Windows string.
// Out-of-range native UTF-32 values become U+FFFD; no invalid scalar is shifted.
namespace PortableUtf16
{
    inline std::u16string Encode(std::wstring_view text)
    {
        std::u16string result;
        result.reserve(text.size());
        for (wchar_t value : text)
        {
            std::uint32_t code = static_cast<std::uint32_t>(value);
            if (sizeof(wchar_t) == 2 || code <= 0xffff)
                result.push_back(static_cast<char16_t>(code));
            else if (code <= 0x10ffff)
            {
                code -= 0x10000;
                result.push_back(static_cast<char16_t>(0xd800 + (code >> 10)));
                result.push_back(static_cast<char16_t>(0xdc00 + (code & 0x3ff)));
            }
            else result.push_back(u'\ufffd');
        }
        return result;
    }

    inline std::wstring Decode(std::u16string_view text)
    {
        std::wstring result;
        result.reserve(text.size());
        for (std::size_t i = 0; i < text.size(); ++i)
        {
            std::uint32_t code = text[i];
            if (sizeof(wchar_t) > 2 && code >= 0xd800 && code <= 0xdbff &&
                i + 1 < text.size() && text[i + 1] >= 0xdc00 && text[i + 1] <= 0xdfff)
            {
                code = 0x10000 + ((code - 0xd800) << 10) + (text[++i] - 0xdc00);
            }
            result.push_back(static_cast<wchar_t>(code));
        }
        return result;
    }

    inline std::u16string ReadLE(const void* bytes, std::size_t units)
    {
        const auto* data = static_cast<const unsigned char*>(bytes);
        std::u16string result(units, 0);
        for (std::size_t i = 0; i < units; ++i)
            result[i] = static_cast<char16_t>(data[2*i] | (unsigned(data[2*i+1]) << 8));
        return result;
    }

    inline void WriteLE(void* bytes, std::u16string_view text)
    {
        auto* data = static_cast<unsigned char*>(bytes);
        for (std::size_t i = 0; i < text.size(); ++i)
        {
            data[2*i] = static_cast<unsigned char>(text[i]);
            data[2*i+1] = static_cast<unsigned char>(text[i] >> 8);
        }
    }

    inline std::string Bytes(std::u16string_view text)
    {
        std::string result(text.size() * 2, '\0');
        WriteLE(result.data(), text);
        return result;
    }

    inline std::size_t Length(const wchar_t* text, std::size_t capacity)
    {
        std::size_t size = 0;
        while (size < capacity && text[size]) ++size;
        return size;
    }

    // The limit counts Windows code units, including space for the terminator.
    inline void CopyHost(wchar_t* out, std::size_t capacity, std::wstring_view text,
                         std::size_t unitCapacity)
    {
        if (!capacity || !unitCapacity) return;
        auto units = Encode(text);
        if (units.size() >= unitCapacity) units.resize(unitCapacity - 1);
        const auto native = Decode(units);
        std::size_t i = 0;
        for (; i + 1 < capacity && i < native.size(); ++i) out[i] = native[i];
        for (; i < capacity; ++i) out[i] = 0;
    }
}
