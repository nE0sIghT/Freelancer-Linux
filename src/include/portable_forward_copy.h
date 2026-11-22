#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace PortableForwardCopy
{
    // REP MOVSD reads and writes one DWORD at a time, including overlapping spans.
    // Whole-span memcpy/memmove and byte-at-a-time copies have different semantics.
    inline void Dwords(void* destination, const void* source, std::size_t count)
    {
        auto* out = static_cast<unsigned char*>(destination);
        const auto* in = static_cast<const unsigned char*>(source);
        for (std::size_t i = 0; i < count; ++i)
        {
            std::uint32_t word;
            std::memcpy(&word, in + i * 4, 4);
            std::memcpy(out + i * 4, &word, 4);
        }
    }

    inline void Bytes(void* destination, const void* source, std::size_t count)
    {
        auto* out = static_cast<unsigned char*>(destination);
        const auto* in = static_cast<const unsigned char*>(source);
        for (std::size_t i = 0; i < count; ++i) out[i] = in[i];
    }
}
