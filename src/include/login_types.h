#pragma once

#include <cstddef>
#include <cstdint>

// Shared native API argument. All modules use the same compiler/wchar_t ABI.
// Field names retain their retail labels; they are not native byte offsets.
#pragma pack(push, 1)
struct SLoginInfo
{
    wchar_t AccountName[40];
    unsigned char Field_0x50[0x50]; // opaque retail gap, not sent by login
    wchar_t Field_0xA0[16];
    std::uint32_t CreateFlag;
    std::uint32_t Pad_C4;
};

// Reference layout of the retail Windows API argument, NOT the network packet.
struct SLoginInfoRetailLayout
{
    char16_t AccountName[40];
    unsigned char Gap50[0x50];
    char16_t SecondString[16];
    std::uint32_t CreateFlag;
    std::uint32_t PadC4;
};
#pragma pack(pop)
static_assert(sizeof(char16_t) == 2, "UTF-16 unit");
static_assert(sizeof(SLoginInfoRetailLayout) == 0xc8, "retail login argument size");
static_assert(offsetof(SLoginInfoRetailLayout, SecondString) == 0xa0, "retail second string");
static_assert(offsetof(SLoginInfoRetailLayout, CreateFlag) == 0xc0, "retail flag");
static_assert(offsetof(SLoginInfo, Field_0xA0) == 40 * sizeof(wchar_t) + 0x50,
              "native login second string");
static_assert(offsetof(SLoginInfo, CreateFlag) == 56 * sizeof(wchar_t) + 0x50,
              "native login flag");
static_assert(sizeof(SLoginInfo) == 56 * sizeof(wchar_t) + 0x58, "native login size");
#if defined(_WIN32)
static_assert(sizeof(SLoginInfo) == 0xc8, "Windows reference login layout");
#endif
