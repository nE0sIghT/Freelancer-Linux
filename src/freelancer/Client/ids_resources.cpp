// Freelancer Decomp: a reimplementation of the Freelancer (2003) game client and engine,
// faithful to the behaviour of the original game.
// This file was reconstructed by reverse engineering the binaries of Freelancer 1.1,
// developed by Digital Anvil.
// Author: Giperion.

#include "ids_strings.h"
#include <string.h>
#include <wchar.h>
#include <vector>
#if !defined(_WIN32)
#include "portable_utf16.h"
#include <algorithm>
#include <cerrno>
#include <iconv.h>
#endif

namespace
{
    // DAT_0067c3fc (the allocator byte) / DAT_0067c400..DAT_0067c408: the ids resource DLLs,
    // a std::vector<HMODULE>. LAB_0057d7b0 (static init) zeroes it and registers LAB_0057d7e0,
    // which frees the buffer, through atexit. An ids value's high word indexes it.
    std::vector<HMODULE> GIdsModules;

    // FUN_0057d980, cdecl(&ids): the module the high word of *Ids names. In range (unsigned
    // JNC against the element count; an unallocated vector is out of range) the high word is
    // cleared and the element returned -- a registered null handle included; otherwise null
    // and *Ids untouched.
    HMODULE TakeIdsModule(unsigned int* Ids)
    {
        unsigned int const Index = *Ids >> 16;
        if (Index >= GIdsModules.size())
            return nullptr;
        *Ids &= 0xffffu;
        return GIdsModules[Index];
    }

    // FUN_0057d9c0 (.text:0057d9c0-0057da3a), cdecl(module, id, &data, &words): both outputs
    // zeroed first, then the resource of type 0x17 named by the numeric id. False on a missing
    // resource or a failed load / lock; otherwise the word count (SizeofResource >> 1) and the
    // locked pointer.
#if defined(_WIN32)
    bool LoadRawTextResource(HMODULE Module, unsigned int Id, wchar_t const** OutData,
                              unsigned int* OutWordCount)
    {
        *OutData = nullptr;
        *OutWordCount = 0;

        HRSRC ResourceInfo = FindResourceExA(Module, MAKEINTRESOURCEA(0x17), MAKEINTRESOURCEA(Id), 0);
        if (ResourceInfo == nullptr)
            return false;

        DWORD SizeBytes = SizeofResource(Module, ResourceInfo);
        HGLOBAL ResourceData = LoadResource(Module, ResourceInfo);
        if (ResourceData == nullptr)
            return false;

        LPVOID Data = LockResource(ResourceData);
        if (Data == nullptr)
            return false;

        *OutWordCount = SizeBytes >> 1;
        *OutData = static_cast<wchar_t const*>(Data);
        return true;
    }
#endif
}

unsigned int RegisterIdsResourceModule(HMODULE Module)
{
    // FUN_0057d800 (.text:0057d800-0057d97d), cdecl(module): the element count before the
    // insert, shifted into the high word (the ids base of this DLL), then push_back -- no
    // null test and no duplicate test (0x0057d925 in-place path, 0x0057d86c grow path).
    unsigned int const Base = static_cast<unsigned int>(GIdsModules.size()) << 16;
    GIdsModules.push_back(Module);
    return Base;
}

HMODULE GetIdsResourceModule(unsigned int Ids)
{
    return TakeIdsModule(&Ids);
}

unsigned int GetIdsStringW(unsigned int Ids, wchar_t* Dest, int DestChars)
{
    // FUN_00434720 (.text:00434720-004347d2), cdecl(unused, ids, dest, count); the first
    // argument is never read. FUN_0057d980 runs on the ids copy first, so the block and entry
    // below come from the low word only when the high word named a registered module; a null
    // module (out of range, or a registered null handle) goes to FindResourceExA as is, which
    // searches the process image.
    HMODULE const Module = TakeIdsModule(&Ids);
    if (Dest != nullptr && DestChars < 1)
        return 0;

#if !defined(_WIN32)
    // Resource storage is always counted UTF-16LE, independent of host wchar_t.
    auto fail = [&]() -> unsigned int {
        if (Dest) Dest[0] = L'\0';
        return 0;
    };
    unsigned int const Block = ((Ids >> 4) + 1) & 0xffffu;
    HRSRC const Info = FindResourceExA(Module, MAKEINTRESOURCEA(6),
                                     MAKEINTRESOURCEA(Block), 0);
    if (!Info) return fail();
    auto const* Bytes = static_cast<const unsigned char*>(
        LockResource(LoadResource(Module, Info)));
    std::size_t const Size = SizeofResource(Module, Info);
    if (!Bytes || (Size & 1)) return fail();
    std::size_t Offset = 0;
    for (unsigned int Entry = 0; Entry <= (Ids & 15u); ++Entry)
    {
        if (Size - Offset < 2) return fail();
        unsigned int const Units = Bytes[Offset] | unsigned(Bytes[Offset+1]) << 8;
        Offset += 2;
        if (Units > (Size - Offset) / 2) return fail();
        if (Entry == (Ids & 15u))
        {
            auto Text = PortableUtf16::Decode(PortableUtf16::ReadLE(Bytes + Offset, Units));
            if (!Dest) return static_cast<unsigned int>(Text.size());
            auto const Count = std::min(Text.size(), static_cast<std::size_t>(DestChars - 1));
            std::copy_n(Text.data(), Count, Dest);
            Dest[Count] = L'\0';
            return static_cast<unsigned int>(Count);
        }
        Offset += Units * 2;
    }
    return fail();
#else
    // 0x0043474b..0x00434765: RT_STRING block (ids >> 4) + 1 as a WORD, entry ids & 0xf.
    unsigned short const Block = static_cast<unsigned short>((Ids >> 4) + 1);
    unsigned int Entry = Ids & 0xfu;
    HRSRC const ResourceInfo =
        FindResourceExA(Module, MAKEINTRESOURCEA(6), MAKEINTRESOURCEA(Block), 0);
    unsigned short const* Cursor = nullptr;
    if (ResourceInfo != nullptr)
        Cursor = static_cast<unsigned short const*>(
            LockResource(LoadResource(Module, ResourceInfo)));
    if (Cursor == nullptr)
    {
        // 0x00434782.
        if (Dest != nullptr)
            Dest[0] = L'\0';
        return 0;
    }

    // 0x00434792..0x0043479e: step over the entries before this one.
    while (Entry != 0)
    {
        --Entry;
        Cursor = Cursor + Cursor[0] + 1;
    }

    unsigned int const Length = Cursor[0];
    if (Dest == nullptr)
        return Length;

    // 0x004347ae..0x004347cd: min(count - 1, length), unsigned (JC keeps count - 1).
    unsigned int Count = static_cast<unsigned int>(DestChars - 1);
    if (!(Count < Length))
        Count = Length;
    wcsncpy(Dest, reinterpret_cast<wchar_t const*>(Cursor + 1), Count);
    Dest[Count] = L'\0';
    return Count;
#endif
}

unsigned int GetIdsStringA(unsigned int Ids, char* Dest, int DestChars)
{
#if !defined(_WIN32)
    if (Dest && DestChars < 1) return 0;
    wchar_t Wide[512];
    if (!GetIdsStringW(Ids, Wide, 512)) {
        if (Dest) Dest[0] = '\0';
        return 0;
    }
    // The original English client uses Windows-1252 for ANSI resource strings.
    // Keep that boundary distinct from native UTF-8 filenames and wide UI text.
    auto Units = PortableUtf16::Bytes(PortableUtf16::Encode(Wide));
    auto Converter = iconv_open("WINDOWS-1252", "UTF-16LE");
    if (Converter == reinterpret_cast<iconv_t>(-1)) {
        if (Dest) Dest[0] = '\0';
        return 0;
    }
    std::string Ansi(Units.size() + 1, '\0');
    char* Input = Units.data();
    char* Output = Ansi.data();
    std::size_t Left = Units.size(), Room = Ansi.size();
    bool Valid = true;
    while (Left) {
        if (iconv(Converter, &Input, &Left, &Output, &Room) !=
            static_cast<std::size_t>(-1)) break;
        if (errno != EILSEQ || Left < 2 || !Room) { Valid = false; break; }
        unsigned const Unit = static_cast<unsigned char>(Input[0]) |
            unsigned(static_cast<unsigned char>(Input[1])) << 8;
        std::size_t Skip = 2;
        if (Unit >= 0xd800 && Unit <= 0xdbff && Left >= 4) {
            unsigned const Low = static_cast<unsigned char>(Input[2]) |
                unsigned(static_cast<unsigned char>(Input[3])) << 8;
            if (Low >= 0xdc00 && Low <= 0xdfff) Skip = 4;
        }
        Input += Skip;
        Left -= Skip;
        *Output++ = '?';
        --Room;
    }
    iconv_close(Converter);
    auto const Length = static_cast<std::size_t>(Output - Ansi.data());
    if (!Valid || (Dest && Length >= static_cast<std::size_t>(DestChars))) {
        if (Dest) Dest[0] = '\0';
        return 0;
    }
    if (!Dest) return static_cast<unsigned int>(Length + 1);
    std::copy_n(Ansi.data(), Length, Dest);
    Dest[Length] = '\0';
    return static_cast<unsigned int>(Length);
#else
    if (Dest != nullptr && DestChars < 1)
        return 0;

    wchar_t Wide[512];
    unsigned int WideCount = GetIdsStringW(Ids, Wide, 512);
    if (WideCount == 0)
    {
        if (Dest != nullptr)
            Dest[0] = '\0';
        return 0;
    }

    if (Dest == nullptr)
        return static_cast<unsigned int>(WideCharToMultiByte(CP_ACP, 0, Wide, -1, nullptr, 0,
                                                             nullptr, nullptr));

    int Converted = WideCharToMultiByte(CP_ACP, 0, Wide, -1, Dest, DestChars, nullptr, nullptr);
    if (Converted <= 0)
    {
        Dest[0] = '\0';
        return 0;
    }
    return static_cast<unsigned int>(Converted - 1);
#endif
}

unsigned int GetIdsStringWWithRawFallback(unsigned int Ids, wchar_t* Dest, int DestChars)
{
    // FUN_004347e0 (.text:004347e0-00434872), cdecl(unused, ids, dest, count). The STRINGTABLE
    // lookup FUN_00434720 first; only a zero result falls back to the raw resource.
    unsigned int const Copied = GetIdsStringW(Ids, Dest, DestChars);
    if (Copied != 0)
        return Copied;

    // 0x00434808..0x00434835: FUN_0057d980 on the ids copy, then FUN_0057d9c0 with its low
    // word -- the module is not tested (a null one searches the process image).
    HMODULE const Module = TakeIdsModule(&Ids);
#if !defined(_WIN32)
    if (!Dest || DestChars < 1) return 0;
    Dest[0] = L'\0';
    HRSRC const Info = FindResourceExA(Module, MAKEINTRESOURCEA(0x17),
                                     MAKEINTRESOURCEA(Ids & 0xffffu), 0);
    if (!Info) return 0;
    auto const Size = SizeofResource(Module, Info);
    auto const* Bytes = static_cast<const unsigned char*>(
        LockResource(LoadResource(Module, Info)));
    if (!Bytes || Size < 2 || (Size & 1)) return 0;
    // Retail raw text starts after its first UTF-16 word (normally the BOM).
    auto Text = PortableUtf16::Decode(PortableUtf16::ReadLE(Bytes + 2, Size/2 - 1));
    auto const Count = std::min(Text.size(), static_cast<std::size_t>(DestChars - 1));
    std::copy_n(Text.data(), Count, Dest);
    Dest[Count] = L'\0';
    return static_cast<unsigned int>(Count);
#else
    wchar_t const* RawData = nullptr;
    unsigned int RawWordCount = 0;
    if (!LoadRawTextResource(Module, Ids & 0xffffu, &RawData, &RawWordCount))
        return 0;

    // 0x00434837..0x00434864: min(words - 1, count - 1), unsigned (JC keeps words - 1); the text
    // starts one word into the resource (ADD ESI,2); REP MOVS, then the terminator. Dest is
    // written without a null test.
    unsigned int Count = RawWordCount - 1;
    unsigned int const Room = static_cast<unsigned int>(DestChars - 1);
    if (!(Count < Room))
        Count = Room;
    memcpy(Dest, RawData + 1, Count * sizeof(wchar_t));
    Dest[Count] = L'\0';
    return Count;
#endif
}

