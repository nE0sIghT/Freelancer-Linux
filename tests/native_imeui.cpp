// Actual IME classes, SDL composition queue and GDI metrics; virtual draw hooks
// observe the same caller-facing contract the client's derived classes use.
#include "imeui.h"
#include "ImeUiCore.h"
#include "linux_port/text_input.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
unsigned checks;
void check(bool ok, const char* message) {
    ++checks;
    if (!ok) throw std::runtime_error(message);
}
struct Focus final : IMEFocus {
    explicit Focus(HWND window) : IMEFocus(window) {}
    void DrawRect(int,int,int,int,DWORD) override {}
    void DrawTextW(const wchar_t*,unsigned,void*,unsigned) override {}
};
struct Box final : IMEInputBox {
    std::vector<std::wstring> draws;
    std::vector<unsigned short> changes;
    explicit Box(const LOGFONTA* font) : IMEInputBox(font) {}
    void Draw(void*) override {}
    void DrawString(int,int,unsigned,const wchar_t* text) override { draws.emplace_back(text); }
    void UpdatedText(const unsigned short* text) override {
        changes.clear();
        while (*text) changes.push_back(*text++);
    }
};
IMEFocus* current = nullptr;
HWND mainWindow = nullptr;
std::vector<unsigned short> characters;
LRESULT CALLBACK procedure(HWND window,UINT message,WPARAM parameter,LPARAM data) {
    if (current && window == mainWindow) {
        int result = 0;
        const bool handled = current->WndProc(window,message,parameter,data,&result);
        if (message == fl_port::TextEditingMessage) ImeUi_Render(true,false);
        if (handled) return result;
        if (message == WM_CHAR) {
            characters.push_back(static_cast<unsigned short>(parameter));
            current->OnChar(static_cast<UINT>(parameter));
        }
    }
    return DefWindowProcA(window,message,parameter,data);
}
void pump() {
    MSG message{};
    for (unsigned i=0;i<512 && PeekMessageA(&message,nullptr,0,0,PM_NOREMOVE);++i) {
        if (!GetMessageA(&message,nullptr,0,0)) break;
        if (current && current->IgnoreHotKey(&message)) continue;
        TranslateMessage(&message);
        DispatchMessageA(&message);
    }
}
void commit(SDL_Window* window,const char* text) {
    SDL_Event event{};
    event.type = SDL_EVENT_TEXT_INPUT;
    event.text.windowID = SDL_GetWindowID(window);
    event.text.text = text;
    check(SDL_PushEvent(&event),"push committed SDL text");
}
void edit(SDL_Window* window,const char* text,int start=0) {
    SDL_Event event{};
    event.type = SDL_EVENT_TEXT_EDITING;
    event.edit.windowID = SDL_GetWindowID(window);
    event.edit.text = text;
    event.edit.start = start;
    event.edit.length = 0;
    check(SDL_PushEvent(&event),"push SDL preedit");
}
}
int main() try {
    static_assert(sizeof(wchar_t)==4 && sizeof(unsigned short)==2,"native/UTF16 boundary");
    WNDCLASSA klass{};klass.lpfnWndProc=procedure;klass.lpszClassName="native-imeui-test";
    check(RegisterClassA(&klass)!=0,"register IME host");
    mainWindow=CreateWindowExA(0,klass.lpszClassName,"ime",WS_VISIBLE,30,40,400,240,
                              nullptr,nullptr,nullptr,nullptr);
    check(mainWindow!=nullptr,"create actual SDL host window");
    auto* native=reinterpret_cast<SDL_Window*>(mainWindow);
    LOGFONTA font{};font.lfHeight=-16;std::strcpy(font.lfFaceName,"DejaVu Sans");
    {
        Focus focus(mainWindow);current=&focus;
        check(focus.IsImeAvailable(),"SDL text input initializes the actual IME focus");
        Box box(&font);focus.SetFocus(&box,false);
        check(focus.GetFocus()==&box && focus.NumInputBoxes()==1,"actual input-box registration/focus");
        const auto* appearance=focus.GetDefaultAppearance();
        check(appearance->SymbolHeight==24 && appearance->CompositionAlpha==0x80 &&
              appearance->CompositionInputColor==0x00ffff00,"read actual IME resource appearance");
        box.SetInputBufferSize(4);
        check(box.HandleWideChar('A') && box.HandleWideChar(0x3a9) &&
              box.HandleWideChar(0xd83d) && box.HandleWideChar(0xde80),"accept explicit UTF16 units");
        check(box.changes==std::vector<unsigned short>{'A',0x3a9,0xd83d,0xde80},"UTF16 storage is not wchar_t storage");
        check(box.m_pBuffer[4]==0,"UTF16 terminator within allocated capacity");
        check(!box.HandleWideChar('\n'),"control character rejected");
        box.SetInputBufferSize(2);
        check(box.m_dwCaretPos==2 && box.m_pBuffer[0]=='A' && box.m_pBuffer[1]==0x3a9 &&
              box.m_pBuffer[2]==0,"shrinking preserves UTF16 and clamps caret");
        std::vector<unsigned short> title(100,'T');title.back()=0;
        box.SetTitle(title.data());
        check(box.m_Title[30]=='T' && box.m_Title[31]==0 && box.GetMarginX()==1 &&
              box.GetMarginY()==1,"title capacity preserves neighboring fields");
        box.SetInputBufferSize(0);
        check(!box.HandleKey(VK_DELETE),"zero-capacity deletion does not underflow");
        box.HandleWideChar('x');
        check(box.m_pBuffer[0]==0,"zero-capacity insert cannot write beyond the buffer");
        box.SetInputBufferSize(64);characters.clear();pump();
        commit(native,"AΩ🚀B");pump();
        const std::vector<unsigned short> expected{'A',0x3a9,0xd83d,0xde80,'B'};
        check(characters==expected && box.changes==expected,"whole multi-character commit delivered without keydown");
        box.SetInputBufferSize(0);box.SetInputBufferSize(64);characters.clear();
        SDL_Event key{};key.type=SDL_EVENT_KEY_DOWN;key.key.windowID=SDL_GetWindowID(native);
        key.key.key=SDLK_A;key.key.scancode=SDL_SCANCODE_A;
        check(SDL_PushEvent(&key),"push key before its independent text event");
        commit(native,"a");pump();
        check(characters==std::vector<unsigned short>{'a'},"keydown plus text does not duplicate a character");
        box.SetInputBufferSize(0);box.SetInputBufferSize(64);box.draws.clear();characters.clear();
        edit(native,"p",1);edit(native,"拼音",2);pump();
        check(!ImeUi_IsCompositionEmpty(),"preedit is present independently of committed text");
        check(box.m_pBuffer[0]==0 && characters.empty(),"unconfirmed preedit is not committed");
        check(box.draws.size()==2 && box.draws[0]==L"p" && box.draws[1]==L"拼音",
              "editing snapshots retain dispatch order and reach actual font/box callbacks");
        MSG nav{};nav.message=WM_KEYDOWN;nav.wParam=VK_LEFT;
        check(focus.IgnoreHotKey(&nav),"composition owns its navigation keys");
        commit(native,"拼音");pump();
        check(ImeUi_IsCompositionEmpty() && box.changes==std::vector<unsigned short>{0x62fc,0x97f3},
              "confirmed composition commits exactly once");
        edit(native,"pending",3);pump();
        const auto before=box.changes;
        focus.SetFocus(nullptr,false);
        check(ImeUi_IsCompositionEmpty() && box.changes==before && !SDL_TextInputActive(native),
              "focus loss cancels unconfirmed preedit without injecting text");
        focus.SetFocus(&box,false);
        check(SDL_TextInputActive(native),"focus regain restarts actual SDL text input");
        {
            Box other(&font);focus.SetFocus(&other,false);other.HandleWideChar('Z');
            check(focus.GetFocus()==&other,"switch actual input-box ownership");
        }
        focus.SetFocus(&box,false);box.HandleWideChar('!');
        check(focus.GetFocus()==&box,"destroyed focused box does not leave a dangling font owner");
        current=nullptr;
    }
    check(IMEFocus::GetSingleton()==nullptr && !SDL_TextInputActive(native),"IME destructor releases actual native state");
    DestroyWindow(mainWindow);mainWindow=nullptr;
    SDL_Quit();
    std::printf("Native IME UI: %u checks passed\n",checks);
    return 0;
} catch (const std::exception& error) {
    std::fprintf(stderr,"Native IME UI: %s\n",error.what());
    return 1;
}
