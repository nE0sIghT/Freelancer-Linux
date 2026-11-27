// Coordinator-owned acceptance criteria. Do not change expected results to match
// a candidate implementation. See contracts.md for primary contract references.
#include <windows.h>
#include <dinput.h>
#include <SDL3/SDL.h>
#include <cstdio>
#include <cstdint>
#include <csignal>
#include <initializer_list>

static_assert(sizeof(WPARAM) == sizeof(void*) && sizeof(LPARAM) == sizeof(void*) &&
              sizeof(wchar_t) == 4, "native Linux window ABI");
static unsigned checks, failures;
static bool destroying;
static unsigned destructionCount;
static UINT destructionOrder[2];
static bool synchronous = true, alive = true;
static WPARAM wheel;
static unsigned wheelMessages;
static void check(bool condition,const char* name)
{
    ++checks;
    if (!condition) ++failures;
    std::printf("%s %s\n",condition ? "PASS" : "FAIL",name);
}
static LRESULT CALLBACK procedure(HWND window,UINT message,WPARAM wp,LPARAM lp)
{
    if (message == WM_MOUSEWHEEL) { wheel=wp; ++wheelMessages; return 0; }
    if (message == WM_DESTROY || message == WM_NCDESTROY) {
        synchronous = synchronous && destroying;
        alive = alive && SDL_GetWindowID(reinterpret_cast<SDL_Window*>(window)) != 0;
        if (destructionCount < 2) destructionOrder[destructionCount]=message;
        ++destructionCount;
        return 0;
    }
    return DefWindowProcA(window,message,wp,lp);
}
static void pump()
{
    MSG message{};
    for (unsigned i=0;i<512 && PeekMessageA(&message,nullptr,0,0,PM_NOREMOVE);++i) {
        if (!GetMessageA(&message,nullptr,0,0)) break;
        DispatchMessageA(&message);
    }
}
int main()
{
    WNDCLASSA klass{};
    klass.lpfnWndProc=procedure; klass.lpszClassName="coordinator-contract";
    check(RegisterClassA(&klass) != 0,"register real window class");
    HWND window=CreateWindowExA(0,klass.lpszClassName,"contract",0,40,50,320,240,
                                nullptr,nullptr,nullptr,nullptr);
    check(window != nullptr,"create actual SDL window");
    if (!window) return 1;
    auto* native=reinterpret_cast<SDL_Window*>(window);
    const auto id=SDL_GetWindowID(native);
    SetForegroundWindow(window); pump();
    for (int notches:{2,-1}) {
        wheel=0; wheelMessages=0;
        SDL_Event event{}; event.type=SDL_EVENT_MOUSE_WHEEL;
        event.wheel.windowID=id; event.wheel.y=float(notches);
        check(SDL_PushEvent(&event),"inject independent wheel fixture");
        MSG first{},again{},removed{},left{};
        check(PeekMessageA(&first,window,WM_MOUSEWHEEL,WM_MOUSEWHEEL,PM_NOREMOVE),
              "wheel fixture reaches the actual facade");
        check(PeekMessageA(&again,window,WM_MOUSEWHEEL,WM_MOUSEWHEEL,PM_NOREMOVE) &&
              first.wParam == again.wParam,"PM_NOREMOVE preserves the same message");
        check(PeekMessageA(&removed,window,WM_MOUSEWHEEL,WM_MOUSEWHEEL,PM_REMOVE),
              "PM_REMOVE retrieves the message");
        const bool remains=PeekMessageA(&left,window,WM_MOUSEWHEEL,WM_MOUSEWHEEL,PM_NOREMOVE);
        check(!remains,"PM_REMOVE removes the message from the queue");
        // Drain an incorrectly retained message only after recording failure.
        if (remains) GetMessageA(&left,window,WM_MOUSEWHEEL,WM_MOUSEWHEEL);
        DispatchMessageA(&removed);
        check(wheelMessages == 1,"exactly one dispatched wheel message");
        const auto delta=static_cast<std::int16_t>((static_cast<std::uint32_t>(wheel)>>16)&0xffff);
        check(delta == notches*120,"documented high word is signed wheel delta");
        check((static_cast<std::uint32_t>(wheel)&0xffff) == 0,"documented low word is key flags");
    }
    SDL_Event close{};
    close.type = SDL_EVENT_WINDOW_CLOSE_REQUESTED;
    close.window.windowID = id;
    MSG message{};
    check(SDL_PushEvent(&close), "queue close request for the game window");
    check(PeekMessageA(&message, window, WM_SYSCOMMAND, WM_SYSCOMMAND, PM_REMOVE) &&
          message.wParam == SC_CLOSE, "window close routes through the game confirmation");
    check(!PeekMessageA(&message, nullptr, WM_QUIT, WM_QUIT, PM_NOREMOVE),
          "window close leaves the quit decision to the game");
    check(std::raise(SIGINT) == 0, "deliver terminal SIGINT");
    if (PeekMessageA(&message, nullptr, WM_QUIT, WM_QUIT, PM_NOREMOVE)) {
        check(!GetMessageA(&message, nullptr, WM_QUIT, WM_QUIT) && message.message == WM_QUIT,
              "SIGINT terminates the message loop");
    } else {
        check(false, "SIGINT terminates the message loop");
    }
    destructionCount=0; synchronous=true; alive=true;
    destroying=true;
    const BOOL destroyed=DestroyWindow(window);
    destroying=false;
    check(destroyed != 0,"destroy call succeeds");
    check(destructionCount == 2,"destruction callbacks finish before DestroyWindow returns");
    check(destructionCount == 2 && synchronous,"destruction callbacks occur inside DestroyWindow call");
    check(destructionOrder[0] == WM_DESTROY && destructionOrder[1] == WM_NCDESTROY,
          "destruction notification order");
    check(destructionCount == 2 && alive,"SDL window remains alive inside destruction callbacks");
    check(SDL_GetWindowFromID(id) == nullptr,"SDL window is released before call returns");
    // Clean up an asynchronous rejected candidate, without making it pass.
    pump();
    std::printf("checks=%u failures=%u\n",checks,failures);
    return failures ? 1 : 0;
}
