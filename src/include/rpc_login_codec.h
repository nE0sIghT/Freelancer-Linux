#pragma once

#include "login_types.h"
#include "portable_utf16.h"
#include <algorithm>
#include <cstring>
#include <cwctype>

// Fixed-width intermediate packet payload. Network encoding is variable-length:
// flag, byte lengths A/B, then two little-endian UTF-16 strings (no terminators).
struct FPayloadClientLogin
{
    char16_t AccountName[256];
    char16_t Password[256];
    unsigned char CreateFlag;
    unsigned char Pad_0x401[3];
};
static_assert(sizeof(FPayloadClientLogin) == 0x404, "LOGIN packet payload");
static_assert(offsetof(FPayloadClientLogin, Password) == 0x200, "LOGIN second window");
static_assert(offsetof(FPayloadClientLogin, CreateFlag) == 0x400, "LOGIN flag byte");

namespace RpcLoginCodec
{
    inline std::u16string String(const void* data, std::size_t capacity)
    {
        auto text = PortableUtf16::ReadLE(data, capacity);
        const auto end = text.find(u'\0');
        if (end != text.npos) text.resize(end);
        return text;
    }

    inline void Pack(const SLoginInfo& info, FPayloadClientLogin& payload)
    {
        payload = {};
        const auto account = PortableUtf16::Encode({info.AccountName,
            PortableUtf16::Length(info.AccountName, 40)});
        const auto password = PortableUtf16::Encode({info.Field_0xA0,
            PortableUtf16::Length(info.Field_0xA0, 16)});
        PortableUtf16::WriteLE(payload.AccountName, account);
        PortableUtf16::WriteLE(payload.Password, password);
        payload.CreateFlag = static_cast<unsigned char>(info.CreateFlag);
    }

    inline void Unpack(const FPayloadClientLogin& payload, SLoginInfo& info)
    {
        // These are receiver caps in UTF-16 units, including the forced terminator.
        PortableUtf16::CopyHost(info.AccountName, 40,
            PortableUtf16::Decode(String(payload.AccountName, 39)), 40);
        PortableUtf16::CopyHost(info.Field_0xA0, 16,
            PortableUtf16::Decode(String(payload.Password, 15)), 16);
        info.CreateFlag = payload.CreateFlag;
    }

    template<class Stream> bool Encode(FPayloadClientLogin& payload, Stream& stream)
    {
        const auto account = String(payload.AccountName, 256);
        const auto password = String(payload.Password, 256);
        // Preserve retail's byte truncation, including length 256 -> zero.
        const auto lenA = static_cast<unsigned char>(account.size());
        const auto lenB = static_cast<unsigned char>(password.size());
        if (!stream.PutByte(payload.CreateFlag) || !stream.PutByte(lenA) ||
            !stream.PutByte(lenB)) return false;
        if (lenA)
        {
            auto lowered = PortableUtf16::Decode(account);
            for (auto& unit : lowered) unit = static_cast<wchar_t>(std::towlower(unit));
            const auto units = PortableUtf16::Encode(lowered);
            PortableUtf16::WriteLE(payload.AccountName, units);
            if (!stream.PutBytes(payload.AccountName, unsigned(lenA) * 2)) return false;
        }
        return !lenB || stream.PutBytes(payload.Password, unsigned(lenB) * 2);
    }

    template<class Stream> bool Decode(FPayloadClientLogin& payload, Stream& stream)
    {
        // Retail zeroes 0x402 bytes, leaving the final two padding bytes untouched.
        std::memset(&payload, 0, 0x402);
        unsigned char lenA = 0, lenB = 0;
        if (!stream.GetByte(payload.CreateFlag) || !stream.GetByte(lenA) ||
            !stream.GetByte(lenB)) return false;
        return (!lenA || stream.GetBytes(payload.AccountName, unsigned(lenA) * 2)) &&
               (!lenB || stream.GetBytes(payload.Password, unsigned(lenB) * 2));
    }
}
