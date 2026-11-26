#include "ui_page_desc.h"
#include <cstdio>
#include <cstdlib>
#include <cwchar>
#include <unistd.h>

int main()
{
    char path[] = "/tmp/fl-page-test-XXXXXX";
    int fd = mkstemp(path);
    if (fd < 0)
        return 1;
    FILE* f = fdopen(fd, "w");
    if (!f)
    {
        close(fd);
        unlink(path);
        return 2;
    }
    std::fputs("UIStaticText title 0 0 1 1 \"Welcome aboard\"\n"
               "UITextMsgButton button 0 0 1 1 \"Load Game\"\n"
               "UITextEdit input 0 0 1 1 \"Pilot\"\n"
               "UIStaticText extended 0 0 1 1 \"\x89\"\n",
               f);
    if (std::fclose(f) != 0)
    {
        unlink(path);
        return 3;
    }
    int result = 0;
    {
        FUiPageDesc page;
        for (int pass = 0; pass != 3; ++pass)
        {
            if (!page.LoadFromFile(path) || page.GetEntryCount() != 4)
            {
                result = 4;
                break;
            }
            auto entries = page.GetPageData()->Entries;
            if (!entries || entries[4] ||
                std::wcscmp(static_cast<FUiPayloadText*>(entries[0]->Payload)->CaptionUtf16, L"Welcome aboard") ||
                std::wcscmp(static_cast<FUiPayloadTextMsgButton*>(entries[1]->Payload)->CaptionUtf16, L"Load Game") ||
                std::wcscmp(static_cast<FUiPayloadText*>(entries[2]->Payload)->CaptionUtf16, L"Pilot"))
            {
                result = 5;
                break;
            }
            wchar_t const* extended =
                static_cast<FUiPayloadText*>(entries[3]->Payload)->CaptionUtf16;
            if (extended[0] != static_cast<wchar_t>(0xFF89) || extended[1] != 0)
            {
                result = 6;
                break;
            }
        }
    }
    unlink(path);
    return result;
}
