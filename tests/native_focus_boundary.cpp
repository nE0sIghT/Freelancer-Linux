// native-focus-boundary — client focus loss/regain contract at the win32 shim
// and SDL audio boundary, driven by real X focus transitions under Xvfb
// (2026-11-26).  No game DATA, no compositor internals, no gameplay.
//
// Background (source analysis, src/freelancer/Client/window.cpp):
//   * WM_ACTIVATEAPP(wparam) updates ClientPresentAllowed — the
//     WinMain present gate ("presents a frame only while set").  wParam==0 on
//     deactivate; fullscreen additionally releases GPU resources.
//   * WM_SETFOCUS / WM_KILLFOCUS drive ClientInputOnFocusGained/Lost
//     (input_manager reference FUN_0041eac0 / FUN_0041ecf0).
//   * The retail WM_ACTIVATEAPP branch never pauses audio (guarded byte
//     constant -> zero path): music/speech keep running while the window is
//     inactive.  Nothing in linux/src pauses SDL audio anywhere
//     (grep SDL_Pause/StopAudioDevice empty), so the audio thread's
//     independence of focus is the property to pin.
//
// Win32 reference (learn.microsoft.com, WM_ACTIVATEAPP/WM_SETFOCUS):
//   WM_ACTIVATEAPP is process-level: it fires only when activation crosses
//   to/from ANOTHER application.  Deactivation order: WM_ACTIVATEAPP(FALSE)
//   then WM_KILLFOCUS; activation order: WM_ACTIVATEAPP(TRUE) then
//   WM_SETFOCUS.  A thread never receives key-up for keys released while it
//   lost the foreground, but its next GetKeyState after refocus must not
//   report those keys stuck down (the OS clears the thread's key state).
//
// Phases (Xvfb default map; X keycode 25 = 'w', 38 = 'a'):
//   F1 create:     WM_SHOWWINDOW, WM_ACTIVATEAPP(1), WM_SETFOCUS exactly once;
//                  GetFocus/GetForegroundWindow == window.
//   F2 press w:    WM_KEYDOWN(0x57) observed (state MSB set).
//   F3 loss:       WM_KEYUP(0x57) arrives (no stuck keys — SDL's focus-out
//                  auto-release models the OS clear; the unfocused release in
//                  F4 must then produce nothing), then exactly
//                  WM_ACTIVATEAPP(0), WM_KILLFOCUS in that order, once each;
//                  GetFocus/GetForegroundWindow == NULL.
//   F4 release-unfocused: no key messages at all; GetKeyState(0x57) stays up.
//   F5 regain:     exactly WM_ACTIVATEAPP(1), WM_SETFOCUS, in that order, once
//                  each (NO stray WM_KILLFOCUS); accessors == window.
//   F6 typing:     WM_KEYDOWN/WM_CHAR/WM_KEYUP for 'a' — text input restored.
//   F7 cycles:     3 fast loss/regain cycles — exactly 3x(ACTIVATEAPP(0),
//                  KILLFOCUS, ACTIVATEAPP(1), SETFOCUS) per run, final state
//                  active, message count does not drift.
//   F8 audio:      SDL audio stream (dummy backend) callback count keeps
//                  increasing across a 600 ms focus loss while the message
//                  pump keeps running; this does not test game audio timing.
//   F9 game time:  the PRODUCTION frame timer Timing::Delta (libCommon,
//                  retail CTiming.cpp: QPC delta with the 50 ms GetTickCount
//                  cross-check, common_timing.cpp) keeps tracking real time
//                  across a focus loss — the sim clock never freezes at the
//                  boundary (whether the WinMain update itself pauses is
//                  client-level behavior above this boundary).
//   F10 time srcs: shim QueryPerformanceCounter (ns) and GetTickCount (ms)
//                  stay mutually coherent (<10 ms disagreement over 300 ms)
//                  across the same focus transition.
// Exit code = number of failed phases (0 = contract green).
#include "common_timing.h"
#include "linux_port/win32_time.h"
#include "linux_port/win32_user.h"
#include "linux_port/win32_compat.h"

#include <SDL3/SDL.h>
#include <X11/Xlib.h>
#include <X11/extensions/XTest.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <vector>
#include <unistd.h>

namespace
{
    HWND g_Window = nullptr;
    Display* g_Display = nullptr;
    Window g_Root = 0, g_Own = 0;
    int g_Failures = 0;

    struct Rec
    {
        UINT Msg;
        WPARAM Wp;
    };
    const char* g_Phase = "init";
    std::vector<Rec> g_Seen; // captured by the pumping drainer

    // Only focus/input-contract messages are captured; the port's internal
    // text-input editing event (0x817b, fl_port::TextEditingMessage — IME
    // plumbing), WM_MOUSEMOVE/WM_SETCURSOR/WM_PAINT churn and anything else
    // are deliberately out of scope for this contract.
    bool tracked(UINT Msg)
    {
        return Msg == WM_KEYDOWN || Msg == WM_KEYUP || Msg == WM_CHAR ||
               Msg == WM_SYSKEYDOWN || Msg == WM_SYSKEYUP ||
               Msg == WM_ACTIVATEAPP || Msg == WM_SETFOCUS ||
               Msg == WM_KILLFOCUS || Msg == WM_SHOWWINDOW;
    }

    void drain()
    {
        MSG m{};
        while (PeekMessageA(&m, nullptr, 0, 0, PM_REMOVE))
            if (tracked(m.message))
                g_Seen.push_back(Rec{m.message, m.wParam});
    }

    void pump_ms(int Milliseconds)
    {
        timespec Start{}, Now{};
        clock_gettime(CLOCK_MONOTONIC, &Start);
        for (;;)
        {
            drain();
            usleep(2000);
            clock_gettime(CLOCK_MONOTONIC, &Now);
            const long Elapsed = (Now.tv_sec - Start.tv_sec) * 1000L +
                                 (Now.tv_nsec - Start.tv_nsec) / 1000000L;
            if (Elapsed >= Milliseconds)
                return;
        }
    }

    // Exact multiset/order check for one phase.  want may contain -1 as a
    // wildcard param; key-release sets pass order-insensitively via sort.
    void expect(const char* What, const std::vector<std::pair<UINT, WPARAM>>& Want,
                bool Sort = false)
    {
        std::vector<Rec> Got = g_Seen;
        g_Seen.clear();
        std::vector<std::pair<UINT, WPARAM>> W;
        for (const auto& P : Want)
            W.push_back(P);
        if (Sort)
        {
            std::sort(Got.begin(), Got.end(), [](const Rec& a, const Rec& b) {
                return a.Msg < b.Msg;
            });
            std::sort(W.begin(), W.end());
        }
        bool Ok = Got.size() == W.size();
        if (Ok)
            for (size_t i = 0; i < W.size(); ++i)
                if (Got[i].Msg != W[i].first ||
                    (W[i].second != WPARAM(-1) && (Got[i].Wp & 0xFFFF) != W[i].second))
                    Ok = false;
        if (!Ok)
        {
            ++g_Failures;
            std::printf("FAIL %s: got", What);
            for (const auto& R : Got)
                std::printf(" [0x%04x wp=0x%lx]", R.Msg, (unsigned long)(R.Wp & 0xFFFF));
            std::printf(" | want");
            for (const auto& P : W)
                std::printf(" [0x%04x wp=0x%lx]", P.first, (unsigned long)(P.second & 0xFFFF));
            std::printf("\n");
        }
        else
            std::printf("ok   %s (%zu message(s) exact)\n", What, W.size());
    }

    void focus_root()
    {
        XSetInputFocus(g_Display, g_Root, RevertToParent, CurrentTime);
        XSync(g_Display, False);
        pump_ms(250);
    }

    void focus_own()
    {
        XRaiseWindow(g_Display, g_Own);
        XSetInputFocus(g_Display, g_Own, RevertToParent, CurrentTime);
        XSync(g_Display, False);
        pump_ms(250);
    }

    Uint64 g_Callbacks = 0;
    void audio_fill(void* /*ud*/, SDL_AudioStream* /*s*/, int /*a*/, int /*t*/)
    {
        ++g_Callbacks; // SDL audio thread; single writer, read after pump
    }
}

int main()
{
    std::setvbuf(stdout, nullptr, _IONBF, 0);

    WNDCLASSA Class{};
    Class.lpszClassName = "native-focus-boundary";
    Class.lpfnWndProc = DefWindowProcA;
    if (!RegisterClassA(&Class)) { std::fprintf(stderr, "RegisterClassA failed\n"); return 2; }
    g_Window = CreateWindowExA(0, "native-focus-boundary", "focus", WS_VISIBLE,
                               0, 0, 320, 240, nullptr, nullptr, nullptr, nullptr);
    if (!g_Window) { std::fprintf(stderr, "CreateWindowExA failed\n"); return 2; }

    g_Phase = "F1";
    pump_ms(300);
    {
        // Creation must yield exactly one lifecycle set.  WM_PAINT/WM_SETCURSOR/
        // WM_MOUSEMOVE may interleave and are excluded by taking only the three
        // activation messages present (assert count == 1 each, then rebuild).
        std::vector<std::pair<UINT, WPARAM>> Want;
        int show = 0, app = 0, setf = 0;
        for (const auto& R : g_Seen)
        {
            if (R.Msg == WM_SHOWWINDOW) ++show;
            if (R.Msg == WM_ACTIVATEAPP) ++app;
            if (R.Msg == WM_SETFOCUS) ++setf;
        }
        bool Ok = show == 1 && app == 1 && setf == 1 && GetFocus() == g_Window &&
                  GetForegroundWindow() == g_Window;
        if (!Ok)
        {
            ++g_Failures;
            std::printf("FAIL F1 create: show=%d activateapp=%d setfocus=%d GetFocus=%p FG=%p\n",
                        show, app, setf, (void*)GetFocus(), (void*)GetForegroundWindow());
        }
        else
            std::printf("ok   F1 create lifecycle (SHOWWINDOW/ACTIVATEAPP(1)/SETFOCUS once)\n");
        g_Seen.clear();
    }

    g_Display = XOpenDisplay(nullptr);
    if (!g_Display) { std::fprintf(stderr, "no X display\n"); return 2; }
    g_Root = DefaultRootWindow(g_Display);
    Window rw, pp; Window* kids = nullptr; unsigned nk = 0;
    XQueryTree(g_Display, g_Root, &rw, &pp, &kids, &nk);
    for (unsigned i = 0; i < nk; ++i)
    {
        XWindowAttributes wa{};
        if (XGetWindowAttributes(g_Display, kids[i], &wa) && wa.map_state &&
            wa.width >= 300 && wa.height >= 200)
        {
            g_Own = kids[i];
            XRaiseWindow(g_Display, g_Own);
            XSetInputFocus(g_Display, g_Own, RevertToParent, CurrentTime);
            XSync(g_Display, False);
            break;
        }
    }
    XFree(kids);
    pump_ms(200);

    // F2: press and hold 'w' (X keycode 25).
    g_Phase = "F2";
    XTestFakeKeyEvent(g_Display, 25, True, 0);
    XFlush(g_Display);
    pump_ms(120);
    expect("F2 press w -> WM_KEYDOWN(0x57) + WM_CHAR(w)", {{WM_KEYDOWN, 0x57}, {WM_CHAR, 'w'}});
    const bool wDown = (GetKeyState(0x57) & 0x8000) != 0;
    if (!wDown) { ++g_Failures; std::printf("FAIL F2 GetKeyState(w) not pressed\n"); }

    // F3: focus loss while 'w' held.  Expect the phantom WM_KEYUP (SDL
    // focus-out clear == the OS thread-key-state clear Win32 performs),
    // then the deactivation pair in Win32 order, once each.
    g_Phase = "F3";
    focus_root();
    expect("F3 loss -> KEYUP(w), ACTIVATEAPP(0), KILLFOCUS in order",
           {{WM_KEYUP, 0x57}, {WM_ACTIVATEAPP, 0}, {WM_KILLFOCUS, 0}});
    if (GetFocus() != nullptr || GetForegroundWindow() != nullptr)
    {
        ++g_Failures;
        std::printf("FAIL F3 accessors non-null while unfocused\n");
    }
    if (GetKeyState(0x57) & 0x8000) { ++g_Failures; std::printf("FAIL F3 stuck key\n"); }

    // F4: release 'w' while unfocused.  Win32 delivers nothing to a
    // background thread; state must stay clean.
    g_Phase = "F4";
    XTestFakeKeyEvent(g_Display, 25, False, 0);
    XFlush(g_Display);
    pump_ms(150);
    expect("F4 release-while-unfocused -> silent", {});
    if (GetKeyState(0x57) & 0x8000) { ++g_Failures; std::printf("FAIL F4 stuck key\n"); }

    // F5: regain.
    g_Phase = "F5";
    focus_own();
    expect("F5 regain -> ACTIVATEAPP(1), SETFOCUS in order, once",
           {{WM_ACTIVATEAPP, 1}, {WM_SETFOCUS, 0}});
    if (GetFocus() != g_Window || GetForegroundWindow() != g_Window)
    {
        ++g_Failures;
        std::printf("FAIL F5 accessors != window after regain\n");
    }

    // F6: typing works after regain (chat input; text input re-armed).
    g_Phase = "F6";
    XTestFakeKeyEvent(g_Display, 38, True, 0);
    XFlush(g_Display);
    pump_ms(80);
    XTestFakeKeyEvent(g_Display, 38, False, 0);
    XFlush(g_Display);
    pump_ms(80);
    {
        int keydown = 0, ch = 0, keyup = 0;
        for (const auto& R : g_Seen)
        {
            if (R.Msg == WM_KEYDOWN && (R.Wp & 0xFFFF) == 0x41) ++keydown;
            if (R.Msg == WM_CHAR && (R.Wp & 0xFFFF) == 'a') ++ch;
            if (R.Msg == WM_KEYUP && (R.Wp & 0xFFFF) == 0x41) ++keyup;
        }
        bool Ok = keydown == 1 && ch == 1 && keyup == 1;
        if (!Ok) { ++g_Failures; std::printf("FAIL F6 typing after regain: kd=%d char=%d ku=%d\n", keydown, ch, keyup); }
        else std::printf("ok   F6 typing after regain (KEYDOWN/WM_CHAR/KEYUP)\n");
        g_Seen.clear();
    }

    // F7: three fast cycles; exact per-cycle pairs; no drift; active end.
    g_Phase = "F7";
    for (int i = 0; i < 3; ++i)
    {
        focus_root();
        pump_ms(20);
        focus_own();
        pump_ms(20);
    }
    pump_ms(120);
    {
        int appOff = 0, kill = 0, appOn = 0, setf = 0;
        for (const auto& R : g_Seen)
        {
            if (R.Msg == WM_ACTIVATEAPP && (R.Wp & 1) == 0) ++appOff;
            if (R.Msg == WM_ACTIVATEAPP && (R.Wp & 1) == 1) ++appOn;
            if (R.Msg == WM_KILLFOCUS) ++kill;
            if (R.Msg == WM_SETFOCUS) ++setf;
        }
        bool Ok = appOff == 3 && kill == 3 && appOn == 3 && setf == 3 &&
                  GetFocus() == g_Window && GetForegroundWindow() == g_Window;
        if (!Ok) { ++g_Failures; std::printf("FAIL F7 cycles: off=%d kill=%d on=%d set=%d\n", appOff, kill, appOn, setf); }
        else std::printf("ok   F7 3 focus cycles exact, final state active\n");
        g_Seen.clear();
    }

    // F8: audio continuity across a focus loss.  The port opens music/speech
    // through SDL audio streams whose callbacks run on SDL's audio thread;
    // focus transitions must not starve it (Windows: music keeps playing).
    g_Phase = "F8";
    if (!SDL_Init(SDL_INIT_AUDIO))
    {
        ++g_Failures;
        std::printf("FAIL F8 SDL_Init(AUDIO): %s\n", SDL_GetError());
    }
    else
    {
        SDL_AudioSpec Spec{};
        Spec.format = SDL_AUDIO_F32;
        Spec.channels = 2;
        Spec.freq = 48000;
        SDL_AudioStream* Stream =
            SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &Spec, audio_fill, nullptr);
        if (!Stream)
        {
            ++g_Failures;
            std::printf("FAIL F8 open stream: %s\n", SDL_GetError());
        }
        else
        {
            SDL_ResumeAudioDevice(SDL_GetAudioStreamDevice(Stream));
            pump_ms(200);
            const Uint64 Before = g_Callbacks;
            focus_root();
            pump_ms(400); // ~600 ms unfocused with the pump running
            const Uint64 During = g_Callbacks;
            focus_own();
            pump_ms(200);
            const Uint64 After = g_Callbacks;
            bool Ok = Before > 0 && During > Before && After >= During;
            if (!Ok)
                std::printf("FAIL F8 audio callbacks before=%llu during-loss=%llu after=%llu\n",
                            (unsigned long long)Before, (unsigned long long)During,
                            (unsigned long long)After);
            else
                std::printf("ok   F8 audio stream keeps running across focus loss (%llu->%llu)\n",
                            (unsigned long long)Before, (unsigned long long)During);
            if (!Ok) ++g_Failures;
            SDL_CloseAudioDevice(SDL_GetAudioStreamDevice(Stream));
        }
        SDL_QuitSubSystem(SDL_INIT_AUDIO);
    }

    // F9: production frame timer (Timing::Delta, libCommon) across a focus
    // loss: dt must follow real wall time (~0.5-0.6 s here), never freeze to
    // ~0 and never jump beyond the real elapsed window.
    g_Phase = "F9";
    {
        Timing::Delta D;
        timespec T0{}, T1{};
        clock_gettime(CLOCK_MONOTONIC, &T0);
        D.start();
        focus_root();
        pump_ms(500);
        D.stop();
        const double Dt = D.calc_dt();
        clock_gettime(CLOCK_MONOTONIC, &T1);
        const double Real = (T1.tv_sec - T0.tv_sec) + (T1.tv_nsec - T0.tv_nsec) / 1e9;
        const bool Ok = Dt > 0.4 && Dt < Real + 0.25;
        if (!Ok) { ++g_Failures; std::printf("FAIL F9 Timing::Delta across focus loss: dt=%.4f real=%.4f\n", Dt, Real); }
        else std::printf("ok   F9 Timing::Delta tracks real time across focus loss (dt=%.4f real=%.4f)\n", Dt, Real);
    }

    // F10: shim time sources mutually coherent across the transition.
    g_Phase = "F10";
    {
        LARGE_INTEGER Q0{}, Q1{};
        QueryPerformanceCounter(&Q0);
        const DWORD T0 = GetTickCount();
        focus_root();
        focus_own();
        pump_ms(300);
        QueryPerformanceCounter(&Q1);
        const DWORD T1 = GetTickCount();
        const double Qms = double(Q1.QuadPart - Q0.QuadPart) / 1e6; // shim freq: 1e9 ticks/s
        const double Tms = double(DWORD(T1 - T0));
        const double Diff = Qms - Tms;
        const bool Ok = Qms > 250.0 && (Diff < 10.0 && Diff > -10.0);
        if (!Ok) { ++g_Failures; std::printf("FAIL F10 time sources: qpc=%.1fms tick=%.1fms\n", Qms, Tms); }
        else std::printf("ok   F10 QPC/GetTickCount coherent across transitions (%.1f/%.1f ms)\n", Qms, Tms);
    }

    std::printf("VERDICT focus_failures=%d\n", g_Failures);
    XCloseDisplay(g_Display);
    DestroyWindow(g_Window);
    return g_Failures > 0 ? 1 : 0;
}
