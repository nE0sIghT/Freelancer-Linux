#include "portable_chat_space.h"

#include <array>
#include <cstdio>
#include <regex>

static int Failures;
#define CHECK(expr) do { if (!(expr)) { \
    std::fprintf(stderr, "line %d: %s\n", __LINE__, #expr); ++Failures; } } while (0)

int main()
{
    // Measured retail msvcrt/Windows NLS fixture from the chat reconstruction.
    constexpr std::array<unsigned int, 24> spaces = {
        9,10,11,12,13,32,0x1680,0x180e,0x2000,0x2001,0x2002,0x2003,0x2004,
        0x2005,0x2006,0x2007,0x2008,0x2009,0x200a,0x2028,0x2029,0x202f,0x205f,0x3000
    };
    const std::wregex space(PortableChat::SpaceClass());
    for (unsigned int code = 0; code <= 0xffff; ++code)
    {
        bool expected = false;
        for (auto value : spaces) if (value == code) expected = true;
        const std::wstring text(1, static_cast<wchar_t>(code));
        CHECK(std::regex_match(text, space) == expected);
    }
    const std::wregex group(L"^(group|g)" + PortableChat::SpaceClass() + L"+([^\n]*)");
    for (auto value : spaces)
    {
        const std::wstring message = L"group" + std::wstring(1, wchar_t(value)) + L"hello";
        std::wsmatch match;
        CHECK(std::regex_search(message, match, group, std::regex_constants::match_continuous));
        CHECK(match.size() == 3 && match[2].str() == L"hello");
    }
    for (wchar_t value : {wchar_t(0x85),wchar_t(0xa0),wchar_t(0x200b),wchar_t(0x1f680)})
    {
        const std::wstring message = L"group" + std::wstring(1, value) + L"hello";
        CHECK(!std::regex_search(message, group, std::regex_constants::match_continuous));
    }
    const std::wstring multiline = L"unrelated\ngroup hello";
    CHECK(!std::regex_search(multiline, group, std::regex_constants::match_continuous));
    return Failures ? 1 : 0;
}
