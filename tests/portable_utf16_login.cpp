#include "rpc_login_codec.h"
#include "portable_forward_copy.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

static void require(bool condition, const char* text)
{
    if (!condition) { std::fprintf(stderr, "%s\n", text); std::abort(); }
}

struct Stream
{
    std::vector<unsigned char> bytes;
    std::size_t cursor = 0;
    std::size_t capacity = 4096;
    bool PutByte(unsigned char value) { return PutBytes(&value, 1); }
    bool PutBytes(const void* data, unsigned size)
    {
        if (bytes.size() + size > capacity) return false;
        const auto* p = static_cast<const unsigned char*>(data);
        bytes.insert(bytes.end(), p, p + size);
        return true;
    }
    bool GetByte(unsigned char& value) { return GetBytes(&value, 1); }
    bool GetBytes(void* data, unsigned size)
    {
        if (cursor > bytes.size() || size > bytes.size() - cursor) return false;
        std::memcpy(data, bytes.data() + cursor, size);
        cursor += size;
        return true;
    }
};

int main()
{
    unsigned char overlap[]{0,1,2,3,4,5,6,7,8,9,10,11};
    PortableForwardCopy::Dwords(overlap + 2, overlap, 2);
    const unsigned char expectedOverlap[]{0,1,0,1,2,3,2,3,6,7,10,11};
    require(std::memcmp(overlap, expectedOverlap, sizeof(overlap)) == 0,
            "forward DWORD overlap must preserve REP MOVSD granularity");
    unsigned char byteOverlap[]{0,1,2,3,4};
    PortableForwardCopy::Bytes(byteOverlap + 1, byteOverlap, 4);
    require(byteOverlap[4] == 0, "forward byte overlap");
    PortableForwardCopy::Dwords(nullptr, nullptr, 0);
    PortableForwardCopy::Bytes(nullptr, nullptr, 0);
    const auto unicode = PortableUtf16::Encode(L"A\u0416\U0001043a");
    require(unicode == u"A\u0416\U0001043a", "BMP and surrogate pair encode");
    require(PortableUtf16::Decode(unicode) == L"A\u0416\U0001043a", "Unicode decode");
    require(PortableUtf16::Bytes(unicode) == std::string("A\0\x16\x04\x01\xd8\x3a\xdc", 8),
            "little-endian golden bytes");
    const std::u16string malformed{0xd800, u'A', 0xdc00};
    require(PortableUtf16::Encode(PortableUtf16::Decode(malformed)) == malformed,
            "isolated UTF-16 surrogate preservation");
    unsigned char unaligned[9]{};
    PortableUtf16::WriteLE(unaligned + 1, unicode);
    require(PortableUtf16::ReadLE(unaligned + 1, 4) == unicode, "unaligned UTF-16 boundary");

    SLoginInfo info{};
    PortableUtf16::CopyHost(info.AccountName, 40, L"TeSt", 40);
    PortableUtf16::CopyHost(info.Field_0xA0, 16, L"PaSs", 16);
    info.CreateFlag = 0x1234abff;
    FPayloadClientLogin payload{};
    RpcLoginCodec::Pack(info, payload);
    require(reinterpret_cast<unsigned char*>(&payload)[0x400] == 0xff, "flag low byte");
    Stream encoded;
    require(RpcLoginCodec::Encode(payload, encoded), "encode login fields");
    const std::vector<unsigned char> expected{0xff, 4, 4, 't', 0, 'e', 0, 's', 0, 't', 0,
                                             'P', 0, 'a', 0, 'S', 0, 's', 0};
    require(encoded.bytes == expected, "login network golden bytes and password case");
    require(RpcLoginCodec::String(payload.AccountName, 256) == u"test", "in-place lowercase");
    FPayloadClientLogin decoded;
    std::memset(&decoded, 0xa5, sizeof(decoded));
    require(RpcLoginCodec::Decode(decoded, encoded), "decode login fields");
    require(decoded.Pad_0x401[0] == 0 && decoded.Pad_0x401[1] == 0xa5 &&
            decoded.Pad_0x401[2] == 0xa5, "decoder's exact 0x402-byte clearing");
    SLoginInfo received{};
    received.Field_0x50[0] = 0x7e;
    RpcLoginCodec::Unpack(decoded, received);
    require(std::wstring(received.AccountName) == L"test" &&
            std::wstring(received.Field_0xA0) == L"PaSs" && received.CreateFlag == 0xff &&
            received.Field_0x50[0] == 0x7e, "typed delivery and untouched opaque gap");
    for (std::size_t size = 0; size < expected.size(); ++size)
    {
        Stream truncated;
        truncated.bytes.assign(expected.begin(), expected.begin() + size);
        require(!RpcLoginCodec::Decode(decoded, truncated), "truncated packet rejection");
    }
    const std::wstring longName = std::wstring(38, L'A') + L"\U0001043a";
    PortableUtf16::CopyHost(info.AccountName, 40, longName, 40);
    const auto capped = PortableUtf16::Encode(info.AccountName);
    require(capped.size() == 39 && capped.back() == 0xd801,
            "retail truncation counts UTF-16 units, preserving a cut surrogate");
    payload = {};
    const std::u16string all(256, u'A');
    PortableUtf16::WriteLE(payload.AccountName, all);
    Stream wrapped;
    require(RpcLoginCodec::Encode(payload, wrapped) && wrapped.bytes.size() == 3 &&
            wrapped.bytes[1] == 0, "retail length byte wraps 256 to zero without overread");
    payload = {};
    PortableUtf16::WriteLE(payload.AccountName, std::u16string(255, u'B'));
    Stream largest;
    require(RpcLoginCodec::Encode(payload, largest) && largest.bytes.size() == 513,
            "maximum network length");
    require(RpcLoginCodec::Decode(decoded, largest), "maximum length decode");
    RpcLoginCodec::Unpack(decoded, received);
    require(std::wstring(received.AccountName).size() == 39, "receiver caps hostile long name");
    std::puts("Native wide/UTF-16 login boundaries and production field codec passed");
}
