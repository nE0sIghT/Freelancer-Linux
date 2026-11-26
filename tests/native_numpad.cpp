// native-numpad-contract — Win32 numpad behavior with NumLock ON and OFF,
// driven by real XTEST hardware events through the real shim (Xvfb), 2026-11-26.
//
// Windows reference contract (winuser.h constants, verified against
// learn.microsoft.com Virtual-Key Codes + GetKeyState, 2026-11-26):
//   NumLock ON : numpad 0-9 -> WM_KEYDOWN VK 0x60..0x69, KP_PERIOD -> VK_DECIMAL 0x6E
//   NumLock OFF: KP0->VK_INSERT(0x2D) KP1->VK_END(0x23) KP2->VK_DOWN(0x28)
//                KP3->VK_NEXT(0x22)   KP4->VK_LEFT(0x25)  KP5->VK_CLEAR(0x0C)
//                KP6->VK_RIGHT(0x27)  KP7->VK_HOME(0x24)  KP8->VK_UP(0x26)
//                KP9->VK_PRIOR(0x21)  KP_PERIOD->VK_DELETE(0x2E)
//                (0x2F is VK_HELP: the keypad must never press it)
//   Operators are NumLock-independent: VK_MULTIPLY 0x6A, VK_ADD 0x6B,
//   VK_SUBTRACT 0x6D, VK_DIVIDE 0x6F.  KP_ENTER -> VK_RETURN (0x0D) both states.
//   GetKeyState must agree with the delivered WM_KEYDOWN VK (state/event
//   consistency): exactly one of the interpreted VK / navigation VK is
//   pressed while the physical key is held.
//   GetKeyState(VK_NUMLOCK=0x90): HIGH bit = NumLock key physically held,
//   LOW bit = toggle state (flips per press).
//
// Keys arrive as XTEST hardware events (xkb handles NumLock; SDL scancodes
// stay physical, ev.key.mod / SDL_GetModState carry the KMOD_NUM latch --
// both verified facts, see results README).  Window/messages/GetKeyState all
// go through libfl-linux-platform.so.  No game DATA.
//
// Exit code = number of failed cases (0 = contract fully green).

#include "linux_port/win32_user.h"
#include "linux_port/win32_compat.h"

#include <SDL3/SDL.h>
#include <X11/Xlib.h>
#include <X11/extensions/XTest.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <unistd.h>

namespace
{
    Display* g_Display = nullptr;
    HWND g_Window = nullptr;
    int g_Failures = 0;

    void pump_ms(int Milliseconds)
    {
        timespec Start{}, Now{};
        clock_gettime(CLOCK_MONOTONIC, &Start);
        for (;;)
        {
            MSG Msg;
            while (PeekMessageA(&Msg, nullptr, 0, 0, PM_REMOVE))
                ;
            usleep(2000);
            clock_gettime(CLOCK_MONOTONIC, &Now);
            const long Elapsed = (Now.tv_sec - Start.tv_sec) * 1000L +
                                 (Now.tv_nsec - Start.tv_nsec) / 1000000L;
            if (Elapsed >= Milliseconds)
                return;
        }
    }

    // Inject without touching the shim queue: hold_key must be able to
    // capture the WM_KEYDOWN that this press produces.
    void xkey(int Keycode, bool Down)
    {
        XTestFakeKeyEvent(g_Display, Keycode, Down ? True : False, 0);
        XFlush(g_Display);
        usleep(60000);
    }

    // Let the shim pump refresh SDL state / queues for a while.
    void pump_shim(int Milliseconds)
    {
        timespec Start{}, Now{};
        clock_gettime(CLOCK_MONOTONIC, &Start);
        for (;;)
        {
            MSG Msg;
            while (PeekMessageA(&Msg, nullptr, 0, 0, PM_REMOVE))
                ;
            usleep(2000);
            clock_gettime(CLOCK_MONOTONIC, &Now);
            const long Elapsed = (Now.tv_sec - Start.tv_sec) * 1000L +
                                 (Now.tv_nsec - Start.tv_nsec) / 1000000L;
            if (Elapsed >= Milliseconds)
                return;
        }
    }

    // Hold a physical key; capture the first WM_KEYDOWN/WM_SYSKEYDOWN VK and
    // the GetKeyState MSBs for both candidate VKs while held.
    struct Observed
    {
        WORD Vk;        // 0 = no keydown message
        bool OnPressed; // GetKeyState(vkOn) MSB while held
        bool OffPressed;// GetKeyState(vkOff) MSB while held
        bool Help;      // GetKeyState(VK_HELP=0x2F) MSB -- must never be true
    };

    bool msb(int Vk) { return (GetKeyState(Vk) & 0x8000) != 0; }

    Observed hold_key(int Xkc, WORD vkOn, WORD vkOff)
    {
        Observed o{};
        xkey(Xkc, true);
        // Drain and watch.
        for (int i = 0; i < 400 && !o.Vk; ++i)
        {
            o.Help = msb(0x2F);
            MSG m{};
            while (PeekMessageA(&m, nullptr, 0, 0, PM_REMOVE))
                if (m.message == WM_KEYDOWN || m.message == WM_SYSKEYDOWN)
                    o.Vk = LOWORD(m.wParam);
            if (!o.Vk)
            {
                o.OnPressed = msb(vkOn);
                o.OffPressed = msb(vkOff);
                usleep(5000);
            }
        }
        // Final state sample before release.
        o.OnPressed = msb(vkOn);
        o.OffPressed = msb(vkOff);
        o.Help = msb(0x2F);
        xkey(Xkc, false);
        pump_shim(80); // refresh SDL physical state for the after-release check
        return o;
    }

    void check(const Observed& O, WORD ExpVk, bool ExpOn, bool ExpOff, const char* What)
    {
        const bool Ok = O.Vk == ExpVk && O.OnPressed == ExpOn &&
                        O.OffPressed == ExpOff && !O.Help;
        if (!Ok)
        {
            ++g_Failures;
            std::printf("FAIL %-28s vk=0x%02x (want 0x%02x) stateOn=%d(want %d) stateOff=%d(want %d)\n",
                        What, O.Vk, ExpVk, O.OnPressed, ExpOn, O.OffPressed, ExpOff);
        }
        else
        {
            std::printf("ok   %-28s vk=0x%02x state as expected\n", What, O.Vk);
        }
        // Also: after release both candidate VKs must be clear.
        if (ExpVk && msb(ExpVk))
        {
            ++g_Failures;
            std::printf("FAIL %-28s vk 0x%02x still pressed after release\n", What, ExpVk);
        }
    }

    // X11 numpad keycodes for Xvfb's default XKB map (legacy XFree86 keypad
    // layout: 79/80/81 = KP7/8/9, 82 = KP-, 83/84/85 = KP4/5/6, 86 = KP+,
    // 87/88/89 = KP1/2/3, 90 = KP0, 91 = KP.).  Derived empirically by XTEST
    // + SDL_GetScancodeName (see README §4a); calibrate() re-verifies every
    // run and aborts on any mismatch so a keymap change can never silently
    // invalidate the contract results.
    enum
    {
        XK_NUMLOCK = 77,
        XK_KP_0 = 90, XK_KP_1 = 87, XK_KP_2 = 88, XK_KP_3 = 89, XK_KP_4 = 83,
        XK_KP_5 = 84, XK_KP_6 = 85, XK_KP_7 = 79, XK_KP_8 = 80, XK_KP_9 = 81,
        XK_KP_DECIMAL = 91, XK_KP_ENTER = 104, XK_KP_MULTIPLY = 63,
        XK_KP_PLUS = 86, XK_KP_MINUS = 82, XK_KP_DIVIDE = 106,
    };

    // Verify each X keycode produces the SDL scancode the contract assumes.
    // Polls SDL directly; the shim only drains SDL inside its message
    // functions, which are not called during calibration.
    void calibrate()
    {
        const struct { int Xkc; const char* Sc; } Expect[] = {
            {XK_KP_1, "Keypad 1"}, {XK_KP_2, "Keypad 2"}, {XK_KP_3, "Keypad 3"},
            {XK_KP_4, "Keypad 4"}, {XK_KP_5, "Keypad 5"}, {XK_KP_6, "Keypad 6"},
            {XK_KP_7, "Keypad 7"}, {XK_KP_8, "Keypad 8"}, {XK_KP_9, "Keypad 9"},
            {XK_KP_0, "Keypad 0"}, {XK_KP_DECIMAL, "Keypad ."},
            {XK_KP_ENTER, "Keypad Enter"}, {XK_KP_MULTIPLY, "Keypad *"},
            {XK_KP_PLUS, "Keypad +"}, {XK_KP_MINUS, "Keypad -"},
            {XK_KP_DIVIDE, "Keypad /"}, {XK_NUMLOCK, "Numlock"},
        };
        int bad = 0;
        for (const auto& E : Expect)
        {
            XTestFakeKeyEvent(g_Display, E.Xkc, True, 0);
            XFlush(g_Display);
            usleep(30000);
            const char* Got = "-";
            SDL_Event e;
            while (SDL_PollEvent(&e))
                if (e.type == SDL_EVENT_KEY_DOWN)
                {
                    Got = SDL_GetScancodeName(e.key.scancode);
                    break;
                }
            XTestFakeKeyEvent(g_Display, E.Xkc, False, 0);
            XFlush(g_Display);
            usleep(10000);
            while (SDL_PollEvent(&e))
                ;
            if (std::strcmp(Got, E.Sc) != 0)
            {
                ++bad;
                std::printf("CAL FAIL keycode %d -> scancode '%s' (want '%s')\n",
                            E.Xkc, Got, E.Sc);
            }
        }
        if (bad)
        {
            std::fprintf(stderr, "numpad: X-keycode calibration failed (%d keys)\n", bad);
            std::abort();
        }
        std::printf("ok   X-keycode calibration (17 keypad keys)\n");
    }

    void set_numlock(bool On)
    {
        for (int i = 0; i < 4; ++i)
        {
            const bool cur = (SDL_GetModState() & SDL_KMOD_NUM) != 0;
            if (cur == On)
                return;
            xkey(XK_NUMLOCK, true);
            xkey(XK_NUMLOCK, false);
            pump_shim(120);
        }
        std::fprintf(stderr, "numpad: cannot drive NumLock to %d\n", On ? 1 : 0);
        std::abort();
    }

    void drain()
    {
        MSG m{};
        while (PeekMessageA(&m, nullptr, 0, 0, PM_REMOVE))
            ;
    }
}

int main()
{
    std::setvbuf(stdout, nullptr, _IONBF, 0);

    WNDCLASSA Class{};
    Class.lpszClassName = "native-numpad-contract";
    Class.lpfnWndProc = DefWindowProcA;
    if (!RegisterClassA(&Class)) { std::fprintf(stderr, "RegisterClassA failed\n"); return 2; }
    g_Window = CreateWindowExA(0, "native-numpad-contract", "numpad", WS_VISIBLE,
                               0, 0, 320, 240, nullptr, nullptr, nullptr, nullptr);
    if (!g_Window) { std::fprintf(stderr, "CreateWindowExA failed\n"); return 2; }
    pump_ms(200);
    drain();

    g_Display = XOpenDisplay(nullptr);
    if (!g_Display) { std::fprintf(stderr, "no X display\n"); return 2; }
    // Focus the shim window so XTEST keys land on it.
    Window root = DefaultRootWindow(g_Display);
    Window rw, pp; Window* kids = nullptr; unsigned nk = 0;
    XQueryTree(g_Display, root, &rw, &pp, &kids, &nk);
    for (unsigned i = 0; i < nk; ++i)
    {
        XWindowAttributes wa{};
        if (XGetWindowAttributes(g_Display, kids[i], &wa) && wa.map_state &&
            wa.width >= 300 && wa.height >= 200)
        {
            XRaiseWindow(g_Display, kids[i]);
            XSetInputFocus(g_Display, kids[i], RevertToParent, CurrentTime);
            XSync(g_Display, False);
            break;
        }
    }
    XFree(kids); // libX11 owns the child list
    pump_ms(200);
    calibrate();

    // --- M1: digits + decimal, NumLock ON ----------------------------------
    {
        set_numlock(true);
        std::printf("--- NumLock ON ---\n");
        const struct { int Xkc; WORD VkOn; WORD VkOff; const char* Name; } Rows[] = {
            {XK_KP_1, 0x61, 0x23, "KP_1"}, {XK_KP_2, 0x62, 0x28, "KP_2"},
            {XK_KP_3, 0x63, 0x22, "KP_3"}, {XK_KP_4, 0x64, 0x25, "KP_4"},
            {XK_KP_5, 0x65, 0x0C, "KP_5"}, {XK_KP_6, 0x66, 0x27, "KP_6"},
            {XK_KP_7, 0x67, 0x24, "KP_7"}, {XK_KP_8, 0x68, 0x26, "KP_8"},
            {XK_KP_9, 0x69, 0x21, "KP_9"}, {XK_KP_0, 0x60, 0x2D, "KP_0"},
            {XK_KP_DECIMAL, 0x6E, 0x2E, "KP_DECIMAL"},
        };
        for (const auto& R : Rows)
            check(hold_key(R.Xkc, R.VkOn, R.VkOff), R.VkOn, true, false, R.Name);
    }

    // --- M2: same keys, NumLock OFF -> navigation VKs -----------------------
    {
        set_numlock(false);
        std::printf("--- NumLock OFF ---\n");
        const struct { int Xkc; WORD VkOn; WORD VkOff; const char* Name; } Rows[] = {
            {XK_KP_1, 0x61, 0x23, "KP_1"}, {XK_KP_2, 0x62, 0x28, "KP_2"},
            {XK_KP_3, 0x63, 0x22, "KP_3"}, {XK_KP_4, 0x64, 0x25, "KP_4"},
            {XK_KP_5, 0x65, 0x0C, "KP_5"}, {XK_KP_6, 0x66, 0x27, "KP_6"},
            {XK_KP_7, 0x67, 0x24, "KP_7"}, {XK_KP_8, 0x68, 0x26, "KP_8"},
            {XK_KP_9, 0x69, 0x21, "KP_9"}, {XK_KP_0, 0x60, 0x2D, "KP_0"},
            {XK_KP_DECIMAL, 0x6E, 0x2E, "KP_DECIMAL"},
        };
        for (const auto& R : Rows)
            check(hold_key(R.Xkc, R.VkOn, R.VkOff), R.VkOff, false, true, R.Name);
    }

    // --- M3: operators identical in both NumLock states ----------------------
    {
        std::printf("--- operators (both states) ---\n");
        const struct { int Xkc; WORD Vk; const char* Name; } Ops[] = {
            {XK_KP_MULTIPLY, 0x6A, "KP_MULTIPLY"}, {XK_KP_PLUS, 0x6B, "KP_ADD"},
            {XK_KP_MINUS, 0x6D, "KP_SUBTRACT"},    {XK_KP_DIVIDE, 0x6F, "KP_DIVIDE"},
        };
        for (bool on : {true, false})
        {
            set_numlock(on);
            for (const auto& Op : Ops)
            {
                // Operator: VK same in both states; also assert own MSB.
                Observed o = hold_key(Op.Xkc, Op.Vk, 0xFFFF);
                if (o.Vk != Op.Vk || !o.OnPressed)
                {
                    ++g_Failures;
                    std::printf("FAIL %s(NL=%d) vk=0x%02x stateOn=%d (want 0x%02x,1)\n",
                                Op.Name, on, o.Vk, o.OnPressed, Op.Vk);
                }
                else
                    std::printf("ok   %s(NL=%d) vk=0x%02x stateOn=1\n", Op.Name, on, o.Vk);
            }
            // KP_ENTER -> VK_RETURN both states, event AND state (a gap:
            // VK_RETURN originally tracked only the main Return scancode).
            Observed e = hold_key(XK_KP_ENTER, 0x0D, 0xFFFF);
            const bool ClearedAfter = !msb(0x0D); // hold_key() released + pumped
            if (e.Vk != 0x0D || !e.OnPressed || !ClearedAfter)
            {
                ++g_Failures;
                std::printf("FAIL KP_ENTER(NL=%d) vk=0x%02x stateOn=%d clear=%d (want 0x0D,1,1)\n",
                            on, e.Vk, e.OnPressed, ClearedAfter);
            }
            else
                std::printf("ok   KP_ENTER(NL=%d) vk=0x0D stateOn=1 clear=1\n", on);
        }
    }

    // --- M4: VK_NUMLOCK high bit (held) + low bit (toggle), independent -------
    // winuser GetKeyState: "high-order bit 1 -> key down; low-order bit 1 ->
    // toggled".  Drive the full press sequence from NumLock OFF:
    //   idle      -> 0x0000
    //   NL down   -> 0x8001 (held, toggle now ON)
    //   NL up     -> 0x0001
    //   NL down   -> 0x8000 (held, toggle now OFF)
    //   NL up     -> 0x0000
    {
        // Each GetKeyState read waits (bounded) for the shim pump to
        // deliver the state the transition produced; the value compared is
        // still the absolute winuser.h expectation.
        auto wait_state = [](SHORT Want)
        {
            for (int w = 0; w < 400; ++w)
            {
                pump_shim(5);
                if ((GetKeyState(0x90) & 0xFFFF) == Want)
                    return GetKeyState(0x90) & 0xFFFF;
            }
            return GetKeyState(0x90) & 0xFFFF;
        };
        set_numlock(false);
        pump_shim(50);
        const SHORT Idle = wait_state(0x0000);
        xkey(XK_NUMLOCK, true);
        const SHORT HeldOn = wait_state((SHORT)0x8001);
        xkey(XK_NUMLOCK, false);
        const SHORT UpOn = wait_state(0x0001);
        xkey(XK_NUMLOCK, true);
        const SHORT HeldOff = wait_state((SHORT)0x8000);
        xkey(XK_NUMLOCK, false);
        const SHORT UpOff = wait_state(0x0000);
        const SHORT Seq[5] = {Idle, HeldOn, UpOn, HeldOff, UpOff};
        const SHORT Want[5] = {0x0000, (SHORT)0x8001, 0x0001, (SHORT)0x8000, 0x0000};
        const char* Names[5] = {"idle", "down(toggled-on)", "up(on)",
                                "down(toggled-off)", "up(off)"};
        bool Ok = true;
        for (int i2 = 0; i2 < 5; ++i2)
            if (Seq[i2] != Want[i2])
            {
                Ok = false;
                std::printf("FAIL VK_NUMLOCK %s: 0x%04x (want 0x%04x)\n", Names[i2],
                            (unsigned)(Seq[i2] & 0xFFFF), (unsigned)(Want[i2] & 0xFFFF));
            }
        if (Ok)
            std::printf("ok   VK_NUMLOCK held-bit + toggle-bit sequence 0000/8001/0001/8000/0000\n");
        else
            ++g_Failures;
    }

    // --- M5: main Enter still drives VK_RETURN state independently ----------
    {
        xkey(36, true); // X keycode 36 = main Return
        pump_shim(80);
        const bool Held = msb(0x0D);
        xkey(36, false);
        pump_shim(80);
        if (!Held || msb(0x0D))
        {
            ++g_Failures;
            std::printf("FAIL main-Enter VK_RETURN held=%d clear=%d (want 1,1)\n",
                        Held, !msb(0x0D));
        }
        else
            std::printf("ok   main-Enter VK_RETURN held/clear\n");
    }

    // --- M6: auto-repeat NumLock KeyDowns must not flip the toggle ----------
    // XKB's Lock behavior never auto-repeats NumLock itself, but repeat-flag
    // KeyDowns can arrive from other backends/synthetic producers; only a
    // genuine press may toggle.  Repeat events are injected as real SDL3
    // events (SDL_PushEvent), sampled while the physical key is held so the
    // held-free re-sync in GetKeyState cannot mask a wrong mirror value.
    {
        set_numlock(false);
        xkey(XK_NUMLOCK, true); // held: high bit + toggle ON -> 0x8001
        pump_shim(80);
        const unsigned WantDown = 0x8001u; // unsigned compare: (SHORT)0x8001
        bool Ok = (unsigned)(GetKeyState(0x90) & 0xFFFF) == WantDown;
        SDL_Event r{};
        r.key.type = SDL_EVENT_KEY_DOWN;
        r.key.timestamp = SDL_GetTicks();
        r.key.windowID = SDL_GetWindowID(reinterpret_cast<SDL_Window*>(g_Window));
        r.key.scancode = SDL_SCANCODE_NUMLOCKCLEAR;
        r.key.key = SDLK_UNKNOWN;
        r.key.mod = SDL_KMOD_NUM;
        r.key.down = true;
        r.key.repeat = true;
        for (int i = 0; i < 5 && Ok; ++i)
        {
            if (!SDL_PushEvent(&r))
            {
                std::fprintf(stderr, "SDL_PushEvent failed: %s\n", SDL_GetError());
                Ok = false;
                break;
            }
            pump_shim(30);
            if ((unsigned)(GetKeyState(0x90) & 0xFFFF) != WantDown)
                Ok = false;
        }
        r.key.type = SDL_EVENT_KEY_UP;
        r.key.down = false;
        r.key.repeat = false;
        SDL_PushEvent(&r);
        xkey(XK_NUMLOCK, false);
        pump_shim(100);
        if ((unsigned)(GetKeyState(0x90) & 0xFFFF) != 0x0001u)
            Ok = false; // toggle must still be ON
        if (!Ok)
        {
            ++g_Failures;
            std::printf("FAIL VK_NUMLOCK disturbed by auto-repeat (read 0x%04x, want 0x8001 through burst and 0x0001 after)\n",
                        (unsigned)(GetKeyState(0x90) & 0xFFFF));
        }
        else
            std::printf("ok   VK_NUMLOCK ignores auto-repeat KeyDowns\n");
    }

    // --- M7: toggle coherent across focus loss / regain ---------------------
    {
        set_numlock(true);
        pump_shim(80);
        const SHORT Baseline = GetKeyState(0x90) & 0xFFFF; // want 0x0001
        const Window root = DefaultRootWindow(g_Display);
        XSetInputFocus(g_Display, root, RevertToParent, CurrentTime);
        XSync(g_Display, False);
        pump_shim(150);
        const SHORT Lost = GetKeyState(0x90) & 0xFFFF;
        // Re-focus the shim window (same scan as at startup).
        Window rw, pp; Window* kids = nullptr; unsigned nk = 0;
        XQueryTree(g_Display, root, &rw, &pp, &kids, &nk);
        for (unsigned i = 0; i < nk; ++i)
        {
            XWindowAttributes wa{};
            if (XGetWindowAttributes(g_Display, kids[i], &wa) && wa.map_state &&
                wa.width >= 300 && wa.height >= 200)
            {
                XRaiseWindow(g_Display, kids[i]);
                XSetInputFocus(g_Display, kids[i], RevertToParent, CurrentTime);
                XSync(g_Display, False);
                break;
            }
        }
        XFree(kids);
        pump_shim(150);
        const SHORT Gained = GetKeyState(0x90) & 0xFFFF;
        set_numlock(false); // the press path must still work afterwards
        pump_shim(80);
        const SHORT After = GetKeyState(0x90) & 0xFFFF; // want 0x0000
        if (Baseline != 0x0001 || Lost != 0x0001 || Gained != 0x0001 || After != 0x0000)
        {
            ++g_Failures;
            std::printf("FAIL VK_NUMLOCK focus round-trip: base=0x%04x lost=0x%04x regained=0x%04x after=0x%04x (want 0001/0001/0001/0000)\n",
                        (unsigned)Baseline, (unsigned)Lost, (unsigned)Gained, (unsigned)After);
        }
        else
            std::printf("ok   VK_NUMLOCK coherent across focus loss/regain\n");
    }

    std::printf("VERDICT numpad_failures=%d\n", g_Failures);
    XCloseDisplay(g_Display);
    DestroyWindow(g_Window);
    return g_Failures > 0 ? 1 : 0;
}
