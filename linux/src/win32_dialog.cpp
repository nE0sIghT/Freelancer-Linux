#include "linux_port/win32_user.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <codecvt>
#include <cstdio>
#include <cstring>
#include <iconv.h>
#include <locale>
#include <new>
#include <string>
#include <vector>

namespace {
bool utf8(const wchar_t* input,std::string& output) {
    if (!input) { output.clear(); return true; }
    for (auto* cursor=input;*cursor;++cursor) {
        const auto scalar=static_cast<unsigned>(*cursor);
        if (scalar>0x10ffff || (scalar>=0xd800 && scalar<=0xdfff)) return false;
    }
    std::wstring_convert<std::codecvt_utf8<wchar_t>> converter;
    output=converter.to_bytes(input);
    return true;
}
bool ansi(const char* input,std::string& output) {
    if (!input) { output.clear(); return true; }
    std::size_t remaining=std::strlen(input);
    output.resize(remaining*3);
    auto converter=iconv_open("UTF-8","WINDOWS-1252");
    if (converter==reinterpret_cast<iconv_t>(-1)) return false;
    char* source=const_cast<char*>(input);
    char* target=output.data();
    std::size_t room=output.size();
    const auto converted=iconv(converter,&source,&remaining,&target,&room);
    iconv_close(converter);
    if (converted==static_cast<std::size_t>(-1)) return false;
    output.resize(output.size()-room);
    return true;
}
int show(HWND owner,const std::string& message,const std::string& title,unsigned flags) {
    // Only application-modal dialogs and foreground activation are supported.
    // Other desktop/security styles must not silently lose their semantics.
    constexpr unsigned supported=0x10000u|0x300u|0x70u|0xfu;
    if (flags & ~supported) { SetLastError(50); return 0; }
    if (owner && owner!=GetDesktopWindow() && !IsWindow(owner)) {
        SetLastError(1400);return 0;
    }
    struct Button { int id;const char* text; };
    std::vector<Button> choices;
    switch (flags & 0xf) {
    case 0: choices={{IDOK,"OK"}};break;
    case 1: choices={{IDOK,"OK"},{IDCANCEL,"Cancel"}};break;
    case 2: choices={{IDABORT,"Abort"},{IDRETRY,"Retry"},{IDIGNORE,"Ignore"}};break;
    case 3: choices={{IDYES,"Yes"},{IDNO,"No"},{IDCANCEL,"Cancel"}};break;
    case 4: choices={{IDYES,"Yes"},{IDNO,"No"}};break;
    case 5: choices={{IDRETRY,"Retry"},{IDCANCEL,"Cancel"}};break;
    case 6: choices={{IDCANCEL,"Cancel"},{10,"Try Again"},{11,"Continue"}};break;
    default:SetLastError(87);return 0;
    }
    const unsigned defaultIndex=(flags>>8)&3;
    if (defaultIndex>=choices.size()) { SetLastError(87);return 0; }
    std::vector<SDL_MessageBoxButtonData> buttons;
    for (unsigned i=0;i<choices.size();++i) {
        SDL_MessageBoxButtonFlags buttonFlags=0;
        if (i==defaultIndex) buttonFlags|=SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT;
        if (choices[i].id==IDCANCEL || choices.size()==1)
            buttonFlags|=SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT;
        buttons.push_back({buttonFlags,choices[i].id,choices[i].text});
    }
    SDL_MessageBoxData dialog{};
    switch (flags & 0x70) {
    case 0x10:dialog.flags=SDL_MESSAGEBOX_ERROR;break;
    case 0x30:dialog.flags=SDL_MESSAGEBOX_WARNING;break;
    case 0:case 0x20:case 0x40:dialog.flags=SDL_MESSAGEBOX_INFORMATION;break;
    default:SetLastError(87);return 0;
    }
    dialog.window=owner && owner!=GetDesktopWindow() ? reinterpret_cast<SDL_Window*>(owner) : nullptr;
    dialog.title=title.c_str();dialog.message=message.c_str();
    dialog.numbuttons=static_cast<int>(buttons.size());dialog.buttons=buttons.data();
    const bool cancellable=std::any_of(choices.begin(),choices.end(),
        [](const Button& button) { return button.id==IDCANCEL; });
    for (;;) {
        int selected=-1;
        if (!SDL_ShowMessageBox(&dialog,&selected)) {
            std::fprintf(stderr,"%s: %s\nSDL message box failed: %s\n",
                         title.c_str(),message.c_str(),SDL_GetError());
            SetLastError(120);return 0;
        }
        if (selected<0) {
            if (cancellable) return IDCANCEL;
            if (choices.size()==1) return IDOK;
            // Win32 does not dismiss Yes/No or Abort/Retry/Ignore via Escape
            // or the window close control. SDL can report a close with -1.
            continue;
        }
        for (const auto& choice:choices) if (selected==choice.id) return selected;
        SetLastError(87);return 0;
    }
}
}

int MessageBoxA(void* owner,const char* message,const char* caption,unsigned flags) {
    try {
        std::string text,title;
        if (!ansi(message,text) || !ansi(caption ? caption : "Error",title)) {
            SetLastError(1113);return 0;
        }
        return show(owner,text,title,flags);
    } catch (const std::bad_alloc&) { SetLastError(8);return 0; }
}
int WINAPI MessageBoxW(void* owner,const wchar_t* message,const wchar_t* caption,unsigned flags) {
    try {
        std::string text,title;
        if (!utf8(message,text) || !utf8(caption ? caption : L"Error",title)) {
            SetLastError(1113);return 0;
        }
        return show(owner,text,title,flags);
    } catch (const std::bad_alloc&) { SetLastError(8);return 0; }
      catch (const std::range_error&) { SetLastError(1113);return 0; }
}
