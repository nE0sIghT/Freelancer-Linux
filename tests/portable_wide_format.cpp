#include "linux_port/win32_string.h"
#include <cstdio>
#include <cstdlib>

static void Check(bool ok, const char* text)
{
    if (!ok) { std::fprintf(stderr, "%s\n", text); std::abort(); }
}

template<std::size_t N>
static int Format(wchar_t (&output)[N], const wchar_t* format, ...)
{
    va_list args;
    va_start(args, format);
    const int result = _vswprintf(output, format, args);
    va_end(args);
    return result;
}

int main()
{
    wchar_t text[128];
    Check(_swprintf(text, L"%s,  система %s .", L"Питтсбург", L"Нью-Йорк") > 0 &&
          std::wcscmp(text, L"Питтсбург,  система Нью-Йорк .") == 0,
          "the docked location format preserves both Russian names");
    Check(_snwprintf(text, 128, L"%s, %s System.", L"Pittsburgh", L"New York") > 0 &&
          std::wcscmp(text, L"Pittsburgh, New York System.") == 0,
          "bounded formatting preserves both wide names");
    Check(Format(text, L"%s - %d%%", L"Charging", 37) == 14 &&
          std::wcscmp(text, L"Charging - 37%") == 0, "Windows wide string with number/percent");
    Check(Format(text, L"%S %hs %ls %ws", "date", "time", L"wide", L"also") >= 0 &&
          std::wcscmp(text, L"date time wide also") == 0, "Windows narrow/explicit-width conversions");
    Check(Format(text, L"%c %C", L'X', 'Y') == 3 && std::wcscmp(text, L"X Y") == 0,
          "Windows character conversions");
    Check(Format(text, L"[%*.*s]", 5, 2, L"abcd") == 7 && std::wcscmp(text, L"[   ab]") == 0,
          "dynamic width and precision retain argument order");
    Check(Format(text, L"%I64d %I32u", 9223372036854775807LL, 42u) >= 0 &&
          std::wcscmp(text, L"9223372036854775807 42") == 0, "Windows integer width conversions");
    Check(Format(text, L"%2$s:%1$d", 7, L"value") >= 0 &&
          std::wcscmp(text, L"value:7") == 0, "positional conversion retained");
    wchar_t shortText[4] = {L'x', L'x', L'x', L'x'};
    Check(Format(shortText, L"%s", L"toolong") < 0 && shortText[3] == 0,
          "bounded native formatting cannot overflow or leave an unterminated tail");
    std::puts("Windows wide-format boundary passed");
}
