// Independent SDK/COM contracts; expectations are not derived from the provider.
#include <windows.h>
#include <dinput.h>
#include <SDL3/SDL.h>
#include <cstdio>
#include <cstdint>
static unsigned checks, failures;
static void check(bool ok, const char* label) {
    ++checks; failures += !ok;
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", label);
}
static constexpr GUID unknown = {0,0,0,{0xc0,0,0,0,0,0,0,0x46}};
static unsigned enableMessages;
static bool enabledDuringMessage;
static LRESULT CALLBACK procedure(HWND h,UINT m,WPARAM w,LPARAM l) {
    if (m == WM_ENABLE) {
        ++enableMessages;
        enabledDuringMessage = !(GetWindowLongA(h,GWL_STYLE) & 0x08000000u);
        check(enabledDuringMessage == bool(w),"WM_ENABLE observes updated style");
    }
    if (m == 0x400u + 77) return LRESULT(w + l + 17);
    return DefWindowProcA(h,m,w,l);
}
static void check_identity(IUnknown* object) {
    IUnknown* queried = nullptr;
    auto result = object->QueryInterface(unknown, reinterpret_cast<void**>(&queried));
    check(result == 0 && queried == object,"IUnknown identity");
    check(object->AddRef() == 3,"successful IUnknown QI increments refcount");
    object->Release();
    if (queried) {
        auto remaining = queried->Release();
        check(remaining == 1,"releasing QI reference preserves original owner");
        if (remaining) object->Release();
    } else object->Release();
}
int main() {
    const auto& format = c_dfDIMouse2;
    check(format.dwSize == sizeof(DIDATAFORMAT),"DIDATAFORMAT own size");
    check(format.dwObjSize == sizeof(DIOBJECTDATAFORMAT),"DIDATAFORMAT object size");
    check(format.dwDataSize == sizeof(DIMOUSESTATE2),"DIDATAFORMAT native state size");
    check(format.dwFlags == DIDF_RELAXIS,"mouse format relative axes");
    check(format.dwNumObjs == 11 && format.rgodf,"mouse format object count");
    if (format.dwNumObjs == 11 && format.rgodf) {
        for (unsigned i=0;i<3;++i) {
            check(format.rgodf[i].dwOfs == i*sizeof(LONG),"axis object offset");
            check((format.rgodf[i].dwType & DIDFT_AXIS) != 0,"axis object type");
        }
        for (unsigned i=3;i<11;++i) {
            check(format.rgodf[i].dwOfs == offsetof(DIMOUSESTATE2,rgbButtons)+i-3,
                  "button object offset");
            check((format.rgodf[i].dwType & DIDFT_BUTTON) != 0,"button object type");
        }
    }
    IDirectInput8A* factory = nullptr;
    check(DirectInput8Create(nullptr,0x0800,IID_IDirectInput8A,
          reinterpret_cast<void**>(&factory),nullptr) == 0 && factory,"create SDK factory");
    if (!factory) return 1;
    check(factory->QueryInterface(IID_IDirectInput8A,nullptr) < 0,"QI null output rejected");
    check(factory->CreateDevice(GUID_SysMouse,nullptr,nullptr) < 0,
          "CreateDevice null output rejected");
    IDirectInputDevice8A* mouse = nullptr;
    check(factory->CreateDevice(GUID_SysMouse,&mouse,nullptr) == 0 && mouse,
          "create actual mouse interface");
    if (mouse) {
        check(mouse->QueryInterface(IID_IDirectInputDevice8A,nullptr) < 0,
              "device QI null output rejected");
        DIDATAFORMAT copy = format;
        check(mouse->SetDataFormat(&copy) == 0,"data format value accepted independently of pointer");
        copy.dwDataSize = 1;
        check(mouse->SetDataFormat(&copy) < 0,"invalid data format size rejected");
        check_identity(mouse);
    }
    check_identity(factory);
    check(SDL_InitSubSystem(SDL_INIT_VIDEO),"external owner initializes SDL video");
    auto arrow = LoadCursorA(nullptr, IDC_ARROW);
    check(arrow != nullptr,"load actual standard arrow cursor");
    auto previous = GetCursor();
    check(SetCursor(arrow) == previous && GetCursor() == arrow,"SetCursor returns previous handle");
    check(ShowCursor(FALSE) == -1 && !SDL_CursorVisible(),"ShowCursor hides the actual cursor");
    check(ShowCursor(TRUE) == 0 && SDL_CursorVisible(),"ShowCursor shows the actual cursor");
    WNDCLASSA klass{};klass.lpfnWndProc=procedure;klass.lpszClassName="sdk-window-contract";
    check(RegisterClassA(&klass) != 0,"register class");
    auto window = CreateWindowExA(0,klass.lpszClassName,"contract",0,20,30,300,200,
                                  nullptr,nullptr,nullptr,nullptr);
    check(window != nullptr,"create initially hidden window");
    if (!window) return 1;
    auto* native = reinterpret_cast<SDL_Window*>(window);
    check(!IsWindowVisible(window),"absent WS_VISIBLE means initially hidden");
    check((SDL_GetWindowFlags(native)&SDL_WINDOW_HIDDEN) != 0,"actual SDL object initially hidden");
    check(!ShowWindow(window,SW_SHOWNORMAL),"ShowWindow returns prior hidden state");
    check(IsWindowVisible(window) && !(SDL_GetWindowFlags(native)&SDL_WINDOW_HIDDEN),
          "ShowWindow actually shows SDL object");
    check((GetWindowLongA(window,GWL_STYLE)&0x10000000u) != 0,"show updates WS_VISIBLE");
    check(ShowWindow(window,SW_HIDE),"hide returns prior visible state");
    check(!IsWindowVisible(window) && (SDL_GetWindowFlags(native)&SDL_WINDOW_HIDDEN),
          "hide reaches SDL object");
    check(!(GetWindowLongA(window,GWL_STYLE)&0x10000000u),"hide clears WS_VISIBLE");
    int x,y,w,h;SDL_GetWindowPosition(native,&x,&y);SDL_GetWindowSize(native,&w,&h);
    check(SetWindowPos(window,nullptr,800,700,900,800,0x0007),"SetWindowPos no move/size succeeds");
    int ax,ay,aw,ah;SDL_GetWindowPosition(native,&ax,&ay);SDL_GetWindowSize(native,&aw,&ah);
    check(ax==x && ay==y,"SWP_NOMOVE preserves actual position");
    check(aw==w && ah==h,"SWP_NOSIZE preserves actual size");
    check(SetWindowPos(window,nullptr,x+7,y+9,99,88,0x0005),"move with SWP_NOSIZE");
    SDL_GetWindowSize(native,&aw,&ah);
    check(aw==w && ah==h,"move-only operation does not resize");
    check(SetWindowPos(window,nullptr,900,800,w+10,h+12,0x0006),"resize with SWP_NOMOVE");
    SDL_GetWindowPosition(native,&ax,&ay);SDL_GetWindowSize(native,&aw,&ah);
    check(ax==x+7 && ay==y+9,"resize-only operation does not move");
    check(aw==w+10 && ah==h+12,"resize reaches actual SDL object");
    check(SetWindowPos(window,nullptr,0,0,0,0,0x0047) && IsWindowVisible(window)
          && !(SDL_GetWindowFlags(native)&SDL_WINDOW_HIDDEN),"SWP_SHOWWINDOW actually shows");
    check(SetWindowPos(window,nullptr,0,0,0,0,0x0087) && !IsWindowVisible(window)
          && (SDL_GetWindowFlags(native)&SDL_WINDOW_HIDDEN),"SWP_HIDEWINDOW actually hides");
    IDirectInput8A* input = nullptr;
    IDirectInputDevice8A* device = nullptr;
    check(DirectInput8Create(nullptr,0x0800,IID_IDirectInput8A,
          reinterpret_cast<void**>(&input),nullptr) == 0,"relative-mode factory");
    if (input) {
        check(input->CreateDevice(GUID_SysMouse,&device,nullptr) == 0,"relative-mode device");
        if (device) {
            check(device->SetDataFormat(&c_dfDIMouse2) == 0,"relative-mode format");
            check(SetForegroundWindow(window),"relative-mode foreground");
            check(device->SetCooperativeLevel(window,DISCL_EXCLUSIVE|DISCL_FOREGROUND) == 0,
                  "relative-mode cooperative level");
            check(device->Acquire() >= 0 && SDL_GetWindowRelativeMouseMode(native),
                  "exclusive acquisition enables actual unbounded SDL motion");
            check(device->Unacquire() >= 0 && !SDL_GetWindowRelativeMouseMode(native),
                  "unacquire releases actual relative mouse mode");
            check(device->Acquire() >= 0,"reacquire real mouse");
            check(device->Release() == 0 && !SDL_GetWindowRelativeMouseMode(native),
                  "last device release disables relative mouse mode");
        }
        input->Release();
    }
    check(SendMessageA(window,0x400u+77,3,4) == 24,
          "SendMessage synchronously returns actual window procedure result");
    check(!EnableWindow(window,FALSE),"first disable returns previously enabled state");
    check(enableMessages == 1 && !enabledDuringMessage,
          "disable synchronously delivers WM_ENABLE");
    check((GetWindowLongA(window,GWL_STYLE)&0x08000000u) != 0 &&
          (SDL_GetWindowFlags(native)&SDL_WINDOW_NOT_FOCUSABLE),
          "disable updates style and actual SDL focusability");
    check(!SetFocus(window),"disabled window cannot receive keyboard focus");
    check(EnableWindow(window,FALSE) && enableMessages == 1,
          "repeated disable returns prior disabled state without notification");
    check(SendMessageA(window,0x400u+77,3,4) == 24,
          "disabled window still receives explicitly sent messages");
    SDL_Event disabledKey{};disabledKey.type=SDL_EVENT_KEY_DOWN;
    disabledKey.key.windowID=SDL_GetWindowID(native);disabledKey.key.scancode=SDL_SCANCODE_Z;
    check(SDL_PushEvent(&disabledKey),"queue disabled window key fixture");
    MSG disabledMessage{};
    check(!PeekMessageA(&disabledMessage,window,WM_KEYDOWN,WM_KEYDOWN,PM_REMOVE),
          "disabled window drops physical key input");
    check(EnableWindow(window,TRUE),"reenable returns prior disabled state");
    check(enableMessages == 2 && enabledDuringMessage &&
          !(SDL_GetWindowFlags(native)&SDL_WINDOW_NOT_FOCUSABLE),
          "reenable restores actual focusability and notifies once");
    struct KeypadCase { SDL_Scancode sc; WPARAM on, off; };
    const KeypadCase keypad[] = {
        {SDL_SCANCODE_KP_0,0x60,0x2d}, {SDL_SCANCODE_KP_1,0x61,0x23},
        {SDL_SCANCODE_KP_2,0x62,0x28}, {SDL_SCANCODE_KP_3,0x63,0x22},
        {SDL_SCANCODE_KP_4,0x64,0x25}, {SDL_SCANCODE_KP_5,0x65,0x0c},
        {SDL_SCANCODE_KP_6,0x66,0x27}, {SDL_SCANCODE_KP_7,0x67,0x24},
        {SDL_SCANCODE_KP_8,0x68,0x26}, {SDL_SCANCODE_KP_9,0x69,0x21},
        {SDL_SCANCODE_KP_PERIOD,0x6e,0x2e}, {SDL_SCANCODE_KP_ENTER,0x0d,0x0d},
        {SDL_SCANCODE_KP_PLUS,0x6b,0x6b}, {SDL_SCANCODE_KP_MINUS,0x6d,0x6d},
        {SDL_SCANCODE_KP_MULTIPLY,0x6a,0x6a}, {SDL_SCANCODE_KP_DIVIDE,0x6f,0x6f}
    };
    for (const auto& key : keypad) for (bool numlock : {false, true}) {
        for (bool pressed : {true, false}) {
            SDL_Event event{};
            event.type = pressed ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
            event.key.windowID = SDL_GetWindowID(native);
            event.key.scancode = key.sc;
            event.key.mod = numlock ? SDL_KMOD_NUM : 0;
            check(SDL_PushEvent(&event), "queue keypad event");
            MSG message{};
            const UINT type = pressed ? WM_KEYDOWN : WM_KEYUP;
            check(PeekMessageA(&message, window, type, type, PM_REMOVE) &&
                  message.wParam == (numlock ? key.on : key.off),
                  "keypad event maps to expected virtual key");
        }
    }
    RECT client{};
    int actualWidth, actualHeight;
    SDL_GetWindowSize(native, &actualWidth, &actualHeight);
    check(GetClientRect(window, &client) && client.left == 0 && client.top == 0 &&
          client.right == actualWidth && client.bottom == actualHeight,
          "GetClientRect exposes actual client coordinates and dimensions");
    check(!GetClientRect(reinterpret_cast<HWND>(0x1234), &client),
          "GetClientRect rejects an unknown handle");
    check(!GetClientRect(window, nullptr),"GetClientRect rejects null output");
    SDL_Rect display{};
    check(SDL_GetDisplayBounds(SDL_GetPrimaryDisplay(), &display),"independent primary display query");
    check(GetSystemMetrics(0) == display.w && GetSystemMetrics(1) == display.h,
          "screen metrics use the actual primary display ID");
    DestroyWindow(window);
    check((SDL_WasInit(SDL_INIT_VIDEO)&SDL_INIT_VIDEO) != 0,
          "destroy preserves external SDL subsystem ownership");
    window=CreateWindowExA(0,klass.lpszClassName,"visible",0x10000000u,20,30,120,90,
                           nullptr,nullptr,nullptr,nullptr);
    check(window && IsWindowVisible(window) &&
          !(SDL_GetWindowFlags(reinterpret_cast<SDL_Window*>(window))&SDL_WINDOW_HIDDEN),
          "WS_VISIBLE creates actually visible window");
    if (window) DestroyWindow(window);
    SDL_QuitSubSystem(SDL_INIT_VIDEO);
    SDL_Quit(); // The test owns the remaining process SDL lifetime.
    std::printf("checks=%u failures=%u\n",checks,failures);
    return failures ? 1 : 0;
}
