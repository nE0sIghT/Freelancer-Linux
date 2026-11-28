#include "linux_port/win32_user.h"

// Win32 user/window/input/message-pump boundary for the Linux i686 bring-up.
//
// HWND handles carry SDL_Window* values so the pinned DXVK Native SDL3 WSI
// (include/native/wsi/native_sdl3.h: fromHwnd/toHwnd reinterpret casts) can
// use the same object. Window creation, show/hide, focus, geometry, cursor,
// keyboard state and the message pump are real SDL3 operations: SDL3 video
// subsystem init is owned/released by this facade (SDL_InitSubSystem/
// SDL_QuitSubSystem for SDL_INIT_VIDEO, matching the pinned DXVK SDL3 WSI
// contract which also refcounts that subsystem); game windows are created
// with SDL_WINDOW_VULKAN so DXVK's SDL_Vulkan_CreateSurface can attach. SDL
// events
// are translated into Win32 MSG records (PeekMessageA/GetMessageA/
// TranslateMessage/DispatchMessageA) in the order the existing client pump
// (Client/message_pump.cpp + Client/window.cpp ClientWndProc) expects.
//
// Scope-limited operations report explicit failures instead of fake success:
// desktop z-order, menus, GetKeyState toggle bits, unmapped scancodes.

#include "linux_port/win32_compat.h"
#include "linux_port/win32_dinput_glue.h"
#include "linux_port/win32_registry.h"
#include "linux_port/text_input.h"

#include <SDL3/SDL.h>

#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <deque>
#include <string>
#include <vector>
#include <algorithm>
#include <unordered_map>
#include <codecvt>
#include <locale>
#include <stdexcept>

// ---------------------------------------------------------------------------
// Boundary state. This state is private to the facade; no Win32-visible
// layout (MSG/WNDCLASSA/RECT/POINT) is changed by it.
// ---------------------------------------------------------------------------
namespace {

struct ClassEntry {
  ATOM atom;
  WNDCLASSA cls;
};
ClassEntry g_classes[32];
int g_class_count = 0;
ATOM g_next_atom = 1;

struct WindowEntry {
  SDL_Window* sdl;
  ATOM atom;
  UINT style;
  UINT exstyle;
  int x;
  int y;
  int w;
  int h;
  bool visible;
  bool focused;
  bool dirty_paint;
  bool pending_destroy; // destruction notification in progress for this entry
  bool destroy_in_call; // DestroyWindow is currently performing synchronous
                        // WM_DESTROY/WM_NCDESTROY callbacks
  RECT borders; // SDL-measured decorations (left/top/right/bottom)
  LPCSTR class_name;
  WNDPROC wndproc;
  HMENU menu;
  HCURSOR cursor;
};
std::vector<WindowEntry*> g_windows;
SDL_Window* g_primary = nullptr; // first created window (Freelancer game window)
SDL_Window* g_focus = nullptr;   // current keyboard-focus window
SDL_Window* g_foreground = nullptr; // front-most app window (SDL has no full
                                     // z-order; a real focus loss has the
                                     // unmodelled WM take it => nullptr)


// Windows.h Virtual key codes (VK_*); the pinned win32_compat.h defines only
// VK_SHIFT/VK_CONTROL/VK_MENU, so the rest are local constants here.
enum {
  kVK_RETURN = 0x0D, kVK_TAB = 0x09, kVK_BACK = 0x08, kVK_SPACE = 0x20,
  kVK_ESCAPE = 0x1B, kVK_PRIOR = 0x21, kVK_NEXT = 0x22, kVK_END = 0x23,
  kVK_HOME = 0x24, kVK_LEFT = 0x25, kVK_UP = 0x26, kVK_RIGHT = 0x27,
  kVK_DOWN = 0x28, kVK_INSERT = 0x2D, kVK_DELETE = 0x2E, kVK_F1 = 0x70,
  kVK_F2 = 0x71, kVK_F3 = 0x72, kVK_F4 = 0x73, kVK_F5 = 0x74, kVK_F6 = 0x75,
  kVK_F7 = 0x76, kVK_F8 = 0x77, kVK_F9 = 0x78, kVK_F10 = 0x79, kVK_F11 = 0x7A,
  kVK_F12 = 0x7B
};

// Desktop pseudo-window: stable handle whose GetWindowRect tracks display bounds.
const void* const g_desktop = reinterpret_cast<const void*>(std::uintptr_t(0x1));

static bool g_video_initialized = false;
extern HCURSOR g_current_cursor;

// Ensure the video subsystem is up (refcounted: the pinned DXVK SDL3 WSI
// driver does the same, and SDL tracks subsystem references per flag).
static bool ensure_video_subsystem() {
  if (g_video_initialized)
    return true;
  // A window close is routed through its WndProc. SDL quit signals terminate
  // the application even if the game window is unfocused.
  SDL_SetHint(SDL_HINT_QUIT_ON_LAST_WINDOW_CLOSE, "0");
  if (!SDL_InitSubSystem(SDL_INIT_VIDEO)) {
    std::fprintf(stderr, "win32_user: SDL_InitSubSystem(SDL_INIT_VIDEO): %s\n",
                 SDL_GetError());
    SetLastError(120);
    return false;
  }
  g_video_initialized = true;
  return true;
}

static void release_video_subsystem_if_owned() {
  if (g_video_initialized && g_windows.empty()) {
    g_current_cursor = nullptr;
    SDL_QuitSubSystem(SDL_INIT_VIDEO);
    g_video_initialized = false;
  }
}

std::deque<MSG> g_msgs;
SDL_Window* g_text_win = nullptr;    // window SDL text input is enabled for
bool g_alt_down = false;
bool g_cursor_visible = true;
int g_cursor_show_count = 0;
HCURSOR g_current_cursor = nullptr;

// Focus-owned SDL text input: enabled only while a window holds focus, so
// WM_CHAR/IME-style text flows (SDL_EVENT_TEXT_INPUT) are real SDL3 text, not
// synthesized ASCII, and the pair is not duplicated (see TranslateMessage).
static bool set_text_input_for(SDL_Window* w) {
  if (w == g_text_win)
    return true;
  if (g_text_win)
    SDL_StopTextInput(g_text_win);
  g_text_win = nullptr;
  if (!w)
    return true;
  if (!SDL_StartTextInput(w)) {
    std::fprintf(stderr, "win32_user: SDL_StartTextInput: %s\n", SDL_GetError());
    return false;
  }
  g_text_win = w;
  return true;
}
static void release_text_input() {
  if (g_text_win) {
    SDL_StopTextInput(g_text_win);
    g_text_win = nullptr;
  }
}

static bool ci_equal(const char* a, const char* b) {
  if (!a || !b)
    return a == b;
  while (*a && *b) {
    char ca = *a, cb = *b;
    if (ca >= 'A' && ca <= 'Z')
      ca = (char)(ca + 0x20);
    if (cb >= 'A' && cb <= 'Z')
      cb = (char)(cb + 0x20);
    if (ca != cb)
      return false;
    ++a;
    ++b;
  }
  return *a == '\0' && *b == '\0';
}

// MAKELPARAM(x, y): x is the low word, y the high word (Win32 convention).
static inline LPARAM pack_point(int x, int y) {
  return (LPARAM)((((DWORD)(WORD)y) << 16) | ((DWORD)(WORD)x));
}

static HWND event_target_hwnd(SDL_WindowID id) {
  SDL_Window* w = id ? SDL_GetWindowFromID(id) : nullptr;
  if (!w)
    w = g_focus ? g_focus : g_primary;
  return w ? reinterpret_cast<HWND>(w) : nullptr;
}

static void enqueue_msg(UINT message, WPARAM wParam, LPARAM lParam, POINT pt,
                        HWND hwnd) {
  MSG m{};
  m.hwnd = hwnd;
  m.message = message;
  m.wParam = wParam;
  m.lParam = lParam;
  m.time = SDL_GetTicks();
  m.pt = pt;
  g_msgs.push_back(m);
}

struct PendingEditing {
  HWND window;
  fl_port::TextEditingEvent event;
};
std::unordered_map<unsigned, PendingEditing> editing_events;
unsigned next_editing_ticket = 0;
static void queue_editing(HWND window, const char* text, int start, int length) {
  if (!window) return;
  unsigned ticket;
  do { ticket = ++next_editing_ticket; } while (!ticket || editing_events.count(ticket));
  editing_events.emplace(ticket, PendingEditing{window, {text ? text : "", start, length}});
  enqueue_msg(fl_port::TextEditingMessage, ticket, 0, POINT{}, window);
}

static bool is_desktop_handle(HWND hWnd) { return hWnd == g_desktop; }

static WindowEntry* find_window(HWND hWnd) {
  if (!hWnd || hWnd == g_desktop)
    return nullptr;
  SDL_Window* sdl = reinterpret_cast<SDL_Window*>(hWnd);
  for (auto* e : g_windows)
    if (e->sdl == sdl)
      return e;
  return nullptr;
}

// Synchronous teardown runs after the destruction callbacks, while the window
// remains registered and its Vulkan surface can still be released by RP8.
static void finish_pending_destroy(WindowEntry* e) {
  if (!e)
    return;
  SDL_Window* sdl = e->sdl;
  e->pending_destroy = false;
  e->destroy_in_call = false;
  g_windows.erase(std::remove(g_windows.begin(), g_windows.end(), e),
                  g_windows.end());
  if (g_foreground == sdl)
    g_foreground = g_windows.empty() ? nullptr : g_windows.front()->sdl;
  if (g_primary == sdl)
    g_primary = g_windows.empty() ? nullptr : g_windows.front()->sdl;
  if (g_focus == sdl)
    g_focus = nullptr;
  if (g_text_win == sdl)
    release_text_input();
  for (auto it = editing_events.begin(); it != editing_events.end();) {
    if (it->second.window == reinterpret_cast<HWND>(sdl)) it = editing_events.erase(it);
    else ++it;
  }
  SDL_DestroyWindow(sdl);
  delete e;
  release_video_subsystem_if_owned();
}

// Translate one poll sweep of SDL events into Win32 MSG records.
namespace {
// NumLock toggle mirror: see the NUMLOCKCLEAR case in poll_and_queue and
// VK_NUMLOCK in GetKeyState (Windows toggle ordering at key-down).
struct NumLockToggleMirror
{
  bool init = false;
  bool mirror = false;
};
NumLockToggleMirror g_numlock_toggle;
} // namespace

static void poll_and_queue() {
  SDL_Event ev;
  while (SDL_PollEvent(&ev)) {
    // Disabled windows retain paint/lifecycle messages but receive no user
    // keyboard, text or mouse input. Do this before DirectInput sees events.
    const bool userInput = (ev.type >= SDL_EVENT_KEY_DOWN && ev.type <= SDL_EVENT_KEYMAP_CHANGED) ||
        (ev.type >= SDL_EVENT_MOUSE_MOTION && ev.type <= SDL_EVENT_MOUSE_WHEEL);
    if (userInput) {
      const HWND target = reinterpret_cast<HWND>(SDL_GetWindowFromEvent(&ev));
      const auto* entry = find_window(target);
      if (entry && (entry->style & WS_DISABLED)) continue;
    }
    // Same event source feeds the DirectInput8 mouse provider (single
    // consumption from the SDL queue; see win32_dinput.cpp).
    if (ev.type == SDL_EVENT_MOUSE_MOTION || ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN ||
        ev.type == SDL_EVENT_MOUSE_BUTTON_UP || ev.type == SDL_EVENT_MOUSE_WHEEL)
      win32_dinput_note_event(&ev);
    switch (ev.type) {
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP: {
      const bool down = (ev.type == SDL_EVENT_KEY_DOWN);
      SDL_Keymod mod = 0;
      SDL_Keycode kc = SDL_GetKeyFromScancode(ev.key.scancode, mod, true);
      WORD vk = 0;
      if (kc >= SDLK_A && kc <= SDLK_Z)
        vk = (WORD)(kc & ~0x20u);
      else if (kc >= SDLK_0 && kc <= SDLK_9)
        vk = (WORD)kc;
      else if (kc >= SDLK_F1 && kc <= SDLK_F12)
        vk = (WORD)(kVK_F1 + (kc - SDLK_F1));
      else {
        switch (kc) {
        case SDLK_LSHIFT:
        case SDLK_RSHIFT:
          vk = VK_SHIFT;
          break;
        case SDLK_LCTRL:
        case SDLK_RCTRL:
          vk = VK_CONTROL;
          break;
        case SDLK_LALT:
        case SDLK_RALT:
          vk = VK_MENU;
          break;
        case SDLK_RETURN:
          vk = kVK_RETURN;
          break;
        case SDLK_TAB:
          vk = kVK_TAB;
          break;
        case SDLK_BACKSPACE:
          vk = kVK_BACK;
          break;
        case SDLK_SPACE:
          vk = kVK_SPACE;
          break;
        case SDLK_ESCAPE:
          vk = kVK_ESCAPE;
          break;
        case SDLK_LEFT:
          vk = kVK_LEFT;
          break;
        case SDLK_RIGHT:
          vk = kVK_RIGHT;
          break;
        case SDLK_UP:
          vk = kVK_UP;
          break;
        case SDLK_DOWN:
          vk = kVK_DOWN;
          break;
        case SDLK_HOME:
          vk = kVK_HOME;
          break;
        case SDLK_END:
          vk = kVK_END;
          break;
        case SDLK_PAGEUP:
          vk = kVK_PRIOR;
          break;
        case SDLK_PAGEDOWN:
          vk = kVK_NEXT;
          break;
        case SDLK_INSERT:
          vk = kVK_INSERT;
          break;
        case SDLK_DELETE:
          vk = kVK_DELETE;
          break;
        default:
          if (kc >= 0x21u && kc <= 0x7Eu)
            vk = (WORD)kc;
          break;
        }
      }
      if (!vk) {
        // Numpad (Win32 contract, winuser.h): digits/decimal decode by the
        // NumLock latch -- ON: VK_NUMPAD0..9 (0x60..0x69) and VK_DECIMAL
        // (0x6E); OFF: the navigation VKs, with KP_5 as VK_CLEAR (0x0C;
        // 0x2F is VK_HELP and must never be generated by the keypad).
        // Operators and KP_ENTER are NumLock-independent.  GetKeyState
        // applies the same decode from SDL_GetModState (state/event
        // consistency).
        const bool numlock = (ev.key.mod & SDL_KMOD_NUM) != 0;
        switch (ev.key.scancode) {
        case SDL_SCANCODE_KP_0: vk = numlock ? 0x60 : VK_INSERT; break;
        case SDL_SCANCODE_KP_1: vk = numlock ? 0x61 : VK_END; break;
        case SDL_SCANCODE_KP_2: vk = numlock ? 0x62 : VK_DOWN; break;
        case SDL_SCANCODE_KP_3: vk = numlock ? 0x63 : 0x22; break; // VK_NEXT
        case SDL_SCANCODE_KP_4: vk = numlock ? 0x64 : VK_LEFT; break;
        case SDL_SCANCODE_KP_5: vk = numlock ? 0x65 : VK_CLEAR; break;
        case SDL_SCANCODE_KP_6: vk = numlock ? 0x66 : VK_RIGHT; break;
        case SDL_SCANCODE_KP_7: vk = numlock ? 0x67 : VK_HOME; break;
        case SDL_SCANCODE_KP_8: vk = numlock ? 0x68 : VK_UP; break;
        case SDL_SCANCODE_KP_9: vk = numlock ? 0x69 : 0x21; break; // VK_PRIOR
        case SDL_SCANCODE_KP_PERIOD: vk = numlock ? VK_DECIMAL : VK_DELETE; break;
        case SDL_SCANCODE_KP_ENTER: vk = VK_RETURN; break;
        case SDL_SCANCODE_KP_MULTIPLY: vk = VK_MULTIPLY; break;
        case SDL_SCANCODE_KP_PLUS:     vk = VK_ADD; break;
        case SDL_SCANCODE_KP_COMMA:    vk = VK_SEPARATOR; break;
        case SDL_SCANCODE_KP_MINUS:    vk = VK_SUBTRACT; break;
        case SDL_SCANCODE_KP_DIVIDE:   vk = VK_DIVIDE; break;
        case SDL_SCANCODE_NUMLOCKCLEAR:
          vk = VK_NUMLOCK;
          // Win32 flips the NumLock toggle on KeyDown: while the key is
          // held after a turn-off press, GetKeyState(VK_NUMLOCK) already
          // reports the low bit cleared (see the pump-time refresh in
          // GetKeyState).  The X11 transport applies NumLock OFF to the mod
          // state only on KeyRelease, so when this press's event did not
          // move the latch, apply the toggle to the shim-side mirror now.
          // ev.key.repeat marks auto-repeat KeyDowns; only a genuine press
          // toggles (XKB's Lock behavior never repeats NumLock itself, but
          // other backends/synthetic producers may still emit repeats).
          if (down && !ev.key.repeat)
          {
            const bool latch = (ev.key.mod & SDL_KMOD_NUM) != 0;
            if (!g_numlock_toggle.init)
            {
              g_numlock_toggle.init = true;
              g_numlock_toggle.mirror = latch;
            }
            else if (latch == g_numlock_toggle.mirror)
              g_numlock_toggle.mirror = !g_numlock_toggle.mirror;
            else
              g_numlock_toggle.mirror = latch;
          }
          break;
        default: break;
        }
      }
      if (!vk)
        break; // unmapped scancode: explicit drop, no fake WM_KEYDOWN
      const bool modifier = (vk == VK_SHIFT || vk == VK_CONTROL || vk == VK_MENU);
      if (vk == VK_MENU)
        g_alt_down = down;
      UINT message;
      if (!modifier && g_alt_down)
        message = down ? WM_SYSKEYDOWN : WM_SYSKEYUP;
      else
        message = down ? WM_KEYDOWN : WM_KEYUP;
      // Win32 WM_KEYDOWN lParam: bit 0x40000000 marks auto-repeat (menu_keymap
      // KeyMapRouteInputMessage tests (lParam & 0xF0000000) == 0x40000000).
      const LPARAM lp = ev.key.repeat ? (LPARAM)0x40000000u : (LPARAM)0;
      enqueue_msg(message, (WPARAM)vk, lp, POINT{}, event_target_hwnd(ev.key.windowID));
      break;
    }
    case SDL_EVENT_TEXT_EDITING:
      queue_editing(event_target_hwnd(ev.edit.windowID), ev.edit.text,
                    ev.edit.start, ev.edit.length);
      break;
    case SDL_EVENT_TEXT_INPUT: {
      // SDL commits may contain many characters with no corresponding keydown
      // (IME, paste, virtual keyboards). Deliver the entire UTF-16 stream once.
      const auto target = event_target_hwnd(ev.text.windowID);
      queue_editing(target, "", 0, 0);
      try {
        std::wstring_convert<std::codecvt_utf8_utf16<char16_t>, char16_t> converter;
        auto units = converter.from_bytes(ev.text.text ? ev.text.text : "");
        for (char16_t unit : units)
          enqueue_msg(WM_CHAR, static_cast<WPARAM>(unit), 0, POINT{}, target);
      } catch (const std::range_error&) { SetLastError(87); }
      break;
    }
    case SDL_EVENT_MOUSE_MOTION: {
      POINT pt{(int)ev.motion.x, (int)ev.motion.y};
      enqueue_msg(WM_MOUSEMOVE, 0, pack_point(pt.x, pt.y), pt, event_target_hwnd(ev.motion.windowID));
      enqueue_msg(WM_SETCURSOR, 0, pack_point(pt.x, pt.y), pt, event_target_hwnd(ev.motion.windowID));
      break;
    }
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP: {
      const bool down = (ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN);
      UINT message = 0;
      switch (ev.button.button) {
      case SDL_BUTTON_LEFT:
        message = down ? WM_LBUTTONDOWN : WM_LBUTTONUP;
        break;
      case SDL_BUTTON_RIGHT:
        message = down ? WM_RBUTTONDOWN : WM_RBUTTONUP;
        break;
      case SDL_BUTTON_MIDDLE:
        message = down ? WM_MBUTTONDOWN : WM_MBUTTONUP;
        break;
      default:
        message = 0; // scope-limited: XBox-style buttons unsupported here
        break;
      }
      if (!message)
        break;
      POINT pt{(int)ev.button.x, (int)ev.button.y};
      enqueue_msg(message, 0, pack_point(pt.x, pt.y), pt, event_target_hwnd(ev.button.windowID));
      break;
    }
    case SDL_EVENT_MOUSE_WHEEL: {
      float fx = 0.f, fy = 0.f;
      SDL_GetMouseState(&fx, &fy);
      POINT pt{(int)fx, (int)fy};
      const int notches = (int)(ev.wheel.y < 0.f ? ev.wheel.y - 0.5f
                                                 : ev.wheel.y + 0.5f);
      const int delta = notches * 120;
      // WM_MOUSEWHEEL wParam high word is the signed wheel delta; the low word
      // carries Ctrl/Alt key flags (none apply to the wheel event itself).
      const WPARAM packed = (WPARAM)(((DWORD)(WORD)delta << 16) | 0u);
      enqueue_msg(WM_MOUSEWHEEL, packed,
                  pack_point(pt.x, pt.y), pt, event_target_hwnd(ev.wheel.windowID));
      break;
    }
    case SDL_EVENT_WINDOW_FOCUS_GAINED: {
      const HWND h = event_target_hwnd(ev.window.windowID);
      enqueue_msg(WM_ACTIVATEAPP, 1, 0, POINT{}, h);
      enqueue_msg(WM_SETFOCUS, 0, 0, POINT{}, h);
      if (g_focus && g_focus != reinterpret_cast<SDL_Window*>(h))
        enqueue_msg(WM_KILLFOCUS, 0, 0, POINT{},
                    reinterpret_cast<HWND>(g_focus));
      g_focus = h ? reinterpret_cast<SDL_Window*>(h) : g_primary;
      if (h)
        g_foreground = reinterpret_cast<SDL_Window*>(h);
      set_text_input_for(g_focus);
      break;
    }
    case SDL_EVENT_WINDOW_FOCUS_LOST: {
      const HWND h = event_target_hwnd(ev.window.windowID);
      enqueue_msg(WM_ACTIVATEAPP, 0, 0, POINT{}, h);
      enqueue_msg(WM_KILLFOCUS, 0, 0, POINT{}, h);
      g_focus = nullptr;
      if (g_foreground && g_foreground == reinterpret_cast<SDL_Window*>(h))
        g_foreground = nullptr; // WM took the foreground (not modelled further)
      set_text_input_for(nullptr); // SDL text input follows the owned focus
      break;
    }
    case SDL_EVENT_WINDOW_MOVED: {
      const HWND h = event_target_hwnd(ev.window.windowID);
      enqueue_msg(WM_MOVE, 0, pack_point(ev.window.data1, ev.window.data2),
                  POINT{ev.window.data1, ev.window.data2}, h);
      enqueue_msg(WM_WINDOWPOSCHANGED, 0, 0, POINT{}, h);
      break;
    }
    case SDL_EVENT_WINDOW_RESIZED: {
      const HWND h = event_target_hwnd(ev.window.windowID);
      enqueue_msg(WM_SIZE, 0, pack_point(ev.window.data1, ev.window.data2),
                  POINT{ev.window.data1, ev.window.data2}, h);
      break;
    }
    case SDL_EVENT_WINDOW_HIDDEN: {
      enqueue_msg(WM_SHOWWINDOW, 0, 0, POINT{},
                  event_target_hwnd(ev.window.windowID));
      break;
    }
    case SDL_EVENT_WINDOW_EXPOSED: {
      enqueue_msg(WM_SHOWWINDOW, 1, 0, POINT{},
                  event_target_hwnd(ev.window.windowID));
      break;
    }
    case SDL_EVENT_WINDOW_CLOSE_REQUESTED: {
      const HWND h = event_target_hwnd(ev.window.windowID);
      if (h == reinterpret_cast<HWND>(g_primary))
        enqueue_msg(WM_SYSCOMMAND, (WPARAM)SC_CLOSE, 0, POINT{}, h);
      else if (h)
        enqueue_msg(WM_CLOSE, 0, 0, POINT{}, h);
      break;
    }
    case SDL_EVENT_QUIT:
      PostQuitMessage(0);
      break;
    default:
      break;
    }
  }
  if (g_primary) {
    WindowEntry* e = find_window(reinterpret_cast<HWND>(g_primary));
    if (e && e->visible && e->dirty_paint) {
      e->dirty_paint = false;
      enqueue_msg(WM_PAINT, 0, 0, POINT{},
                  reinterpret_cast<HWND>(g_primary));
    }
  }
}

// Match a queued MSG for PeekMessageA(PM_NOREMOVE).
static bool queued_match(MSG* out, HWND hWnd, UINT min, UINT max) {
  for (const MSG& m : g_msgs) {
    if (hWnd && !is_desktop_handle(hWnd) && m.hwnd != hWnd)
      continue;
    if ((min == 0 && max == 0) || (m.message >= min && m.message <= max)) {
      *out = m;
      return true;
    }
  }
  return false;
}

static bool take_queued(MSG* out, HWND hWnd, UINT min, UINT max) {
  for (auto it = g_msgs.begin(); it != g_msgs.end(); ++it) {
    const MSG& m = *it;
    if (hWnd && !is_desktop_handle(hWnd) && m.hwnd != hWnd)
      continue;
    if (!((min == 0 && max == 0) || (m.message >= min && m.message <= max)))
      continue;
    *out = m;
    g_msgs.erase(it);
    return true;
  }
  return false;
}

static WORD vk_shift_down() {
  int n = 0;
  const bool* st = SDL_GetKeyboardState(&n);
  SDL_Keymod mod = 0;
  SDL_Scancode l = SDL_GetScancodeFromKey(SDLK_LSHIFT, &mod);
  SDL_Scancode r = SDL_GetScancodeFromKey(SDLK_RSHIFT, &mod);
  bool d = (l >= 0 && l < n && st[l]) || (r >= 0 && r < n && st[r]);
  return d ? 1 : 0;
}

static WORD char_from_vk(WORD vk, WORD shift) {
  if (vk >= 'A' && vk <= 'Z')
    return shift ? vk : (WORD)(vk + 0x20);
  if (vk >= '0' && vk <= '9') {
    if (!shift)
      return vk;
    static const char symbols[] = ")!@#%^&*(";
    return (WORD)symbols[vk - '0'];
  }
  if (vk >= '!' && vk <= '/')
    return vk; // punctuation VKs carry their ASCII code
  switch (vk) {
  case kVK_SPACE:
    return (WORD)' ';
  case kVK_RETURN:
    return (WORD)'\r';
  case kVK_TAB:
    return (WORD)'\t';
  case kVK_BACK:
    return (WORD)'\b';
  default:
    return 0;
  }
}

} // anonymous namespace

// ---------------------------------------------------------------------------
// Extern "C" boundary.
// ---------------------------------------------------------------------------
extern "C" {

ATOM WINAPI RegisterClassExA(const WNDCLASSEXA* lpwcx) {
  if (!lpwcx || g_class_count >= (int)(sizeof(g_classes) / sizeof(g_classes[0])))
    return 0;
  ClassEntry& e = g_classes[g_class_count++];
  e.atom = g_next_atom++;
  e.cls.style = lpwcx->style;
  e.cls.lpfnWndProc = lpwcx->lpfnWndProc;
  e.cls.cbClsExtra = lpwcx->cbClsExtra;
  e.cls.cbWndExtra = lpwcx->cbWndExtra;
  e.cls.hInstance = lpwcx->hInstance;
  e.cls.hIcon = lpwcx->hIcon;
  e.cls.hCursor = lpwcx->hCursor;
  e.cls.hbrBackground = lpwcx->hbrBackground;
  e.cls.lpszMenuName = lpwcx->lpszMenuName;
  e.cls.lpszClassName = lpwcx->lpszClassName;
  return e.atom;
}

ATOM WINAPI RegisterClassA(const WNDCLASSA* lpwc) {
  if (!lpwc || g_class_count >= (int)(sizeof(g_classes) / sizeof(g_classes[0])))
    return 0;
  ClassEntry& e = g_classes[g_class_count++];
  e.atom = g_next_atom++;
  e.cls = *lpwc;
  return e.atom;
}

HWND WINAPI CreateWindowExA(DWORD dwExStyle, LPCSTR lpClassName, LPCSTR lpWindowName,
                            DWORD dwStyle, int X, int Y, int nWidth, int nHeight,
                            HWND hWndParent, HMENU hMenu, HINSTANCE hInstance,
                            LPVOID lpParam) {
  (void)hInstance;
  (void)lpParam;
  if (nWidth <= 0)
    nWidth = 1;
  if (nHeight <= 0)
    nHeight = 1;
  if (!ensure_video_subsystem())
    return nullptr;
  // The pinned DXVK Native SDL3 WSI attaches Vulkan surfaces to this very
  // SDL_Window via SDL_Vulkan_CreateSurface(fromHwnd(hWindow)), so the game
  // window must be created as a Vulkan-usable window (SDL_WINDOW_VULKAN).
  SDL_WindowFlags flags = SDL_WINDOW_VULKAN;
  if (!(dwStyle & WS_VISIBLE))
    flags |= SDL_WINDOW_HIDDEN;
  SDL_Window* w = nullptr;
  WindowEntry* parent_entry = hWndParent ? find_window(hWndParent) : nullptr;
  if (parent_entry) {
    // WS_CHILD: Win32 passes offsets relative to the parent; SDL popup windows
    // take offsets from the parent window origin (documented deviation).
    w = SDL_CreatePopupWindow(parent_entry->sdl, X == CW_USEDEFAULT ? 0 : X,
                              Y == CW_USEDEFAULT ? 0 : Y, nWidth, nHeight, flags);
  } else {
    w = SDL_CreateWindow(lpWindowName ? lpWindowName : lpClassName, nWidth, nHeight,
                         flags);
  }
  if (!w) {
    SetLastError((DWORD)120); // SDL3 3.2 exposes only SDL_GetError text; use a stable marker code
    return nullptr;
  }
  if (X != CW_USEDEFAULT || Y != CW_USEDEFAULT) {
    if (!SDL_SetWindowPosition(w, X == CW_USEDEFAULT ? 0 : X,
                               Y == CW_USEDEFAULT ? 0 : Y)) {
      SetLastError((DWORD)120); // SDL3 3.2 exposes only SDL_GetError text; use a stable marker code
    }
  }
  auto* e = new (std::nothrow) WindowEntry;
  if (!e) {
    SDL_DestroyWindow(w);
    SetLastError(11);
    return nullptr;
  }
  e->sdl = w;
  e->atom = 0;
  e->style = (UINT)dwStyle;
  e->exstyle = (UINT)dwExStyle;
  e->x = e->y = 0;
  e->w = e->h = 0;
  SDL_GetWindowPosition(w, &e->x, &e->y);
  SDL_GetWindowSize(w, &e->w, &e->h);
  if (dwStyle & WS_DISABLED) SDL_SetWindowFocusable(w, false);
  e->visible = (dwStyle & WS_VISIBLE) != 0;
  e->focused = false;
  e->dirty_paint = true;
  e->pending_destroy = false;
  e->destroy_in_call = false;
  e->borders.left = e->borders.top = e->borders.right = e->borders.bottom = 0;
  SDL_GetWindowBordersSize(w, &e->borders.top, &e->borders.left, &e->borders.bottom,
                           &e->borders.right);
  e->class_name = lpClassName;
  e->menu = hMenu;
  e->cursor = nullptr;
  e->wndproc = nullptr;
  for (int i = 0; i < g_class_count; ++i) {
    if (ci_equal(g_classes[i].cls.lpszClassName, lpClassName)) {
      e->atom = g_classes[i].atom;
      e->wndproc = g_classes[i].cls.lpfnWndProc;
      e->cursor = g_classes[i].cls.hCursor;
      break;
    }
  }
  g_windows.push_back(e);
  if (!g_primary)
    g_primary = e->sdl;
  if (!g_foreground)
    g_foreground = e->sdl;
  if (!e->visible)
    SDL_HideWindow(w);
  // Win32 dispatches WM_NCCREATE/WM_CREATE synchronously inside CreateWindow.
  if (e->wndproc) {
    const HWND h = reinterpret_cast<HWND>(e->sdl);
    e->wndproc(h, WM_NCCREATE, 0, 0);
    e->wndproc(h, WM_CREATE, 0, 0);
  }
  return reinterpret_cast<HWND>(e->sdl);
}

LRESULT WINAPI DefWindowProcA(HWND hWnd, UINT Msg, WPARAM wParam, LPARAM lParam) {
  (void)hWnd;
  (void)Msg;
  (void)wParam;
  (void)lParam;
  // The SDK default handles dialog/menu bookkeeping that this port does not
  // model; Freelancer's ClientWndProc routes everything else here.
  return 0;
}

LRESULT WINAPI SendMessageA(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
  auto* entry = find_window(window);
  if (!entry) { SetLastError(1400); return 0; }
  // Synchronous delivery is distinct from the posted-message queue. Copy the
  // callback before entering it because it may destroy its own window.
  const auto procedure = entry->wndproc;
  return procedure ? procedure(window, message, wparam, lparam)
                   : DefWindowProcA(window, message, wparam, lparam);
}

BOOL WINAPI EnableWindow(HWND window, BOOL enabled) {
  auto* entry = find_window(window);
  if (!entry) { SetLastError(1400); return FALSE; }
  const bool wasDisabled = (entry->style & WS_DISABLED) != 0;
  if (wasDisabled == !enabled) return wasDisabled ? TRUE : FALSE;
  if (!SDL_SetWindowFocusable(entry->sdl, enabled != FALSE)) {
    SetLastError(120); return FALSE;
  }
  if (enabled) entry->style &= ~WS_DISABLED;
  else {
    entry->style |= WS_DISABLED;
    if (g_focus == entry->sdl) {
      g_focus = nullptr;
      set_text_input_for(nullptr);
    }
  }
  SendMessageA(window, WM_ENABLE, enabled ? TRUE : FALSE, 0);
  return wasDisabled ? TRUE : FALSE;
}

BOOL WINAPI DestroyWindow(HWND hWnd) {
  WindowEntry* e = find_window(hWnd);
  if (!e) {
    SetLastError(1722);
    return FALSE;
  }
  if (e->pending_destroy) {
    SetLastError(1722); // reentrant DestroyWindow on a pending window
    return FALSE;
  }
  // The SDL window remains registered while WM_DESTROY/WM_NCDESTROY run.
  // Win32 completes that notification inside DestroyWindow and releases the
  // window before returning, so a post-call pump cannot be required to finish
  // teardown.
  e->pending_destroy = true;
  e->destroy_in_call = true;
  if (e->wndproc) {
    e->wndproc(hWnd, WM_DESTROY, 0, 0);
    e->wndproc(hWnd, WM_NCDESTROY, 0, 0);
  }
  e->destroy_in_call = false;
  finish_pending_destroy(e);
  return TRUE;
}

BOOL WINAPI ShowWindow(HWND hWnd, int nCmdShow) {
  WindowEntry* e = find_window(hWnd);
  if (!e) { SetLastError(1400); return FALSE; }
  const BOOL wasVisible = e->visible ? TRUE : FALSE;
  const bool visible = nCmdShow != SW_HIDE;
  const bool succeeded = visible ? SDL_ShowWindow(e->sdl) : SDL_HideWindow(e->sdl);
  if (!succeeded) { SetLastError(120); return FALSE; }
  e->visible = visible;
  if (visible) {
    e->style |= WS_VISIBLE;
    e->dirty_paint = true;
    SDL_RaiseWindow(e->sdl);
  } else e->style &= ~WS_VISIBLE;
  enqueue_msg(WM_SHOWWINDOW, visible ? 1 : 0, 0, POINT{}, hWnd);
  return wasVisible;
}

BOOL WINAPI IsWindow(HWND hWnd) {
  if (is_desktop_handle(hWnd))
    return TRUE;
  return find_window(hWnd) ? TRUE : FALSE;
}

BOOL WINAPI IsWindowVisible(HWND hWnd) {
  WindowEntry* e = find_window(hWnd);
  if (!e)
    return FALSE;
  return e->visible ? TRUE : FALSE;
}

BOOL WINAPI SetWindowPos(HWND hWnd, HWND hWndInsertAfter, int X, int Y, int cx, int cy,
                         UINT uFlags) {
  WindowEntry* e = find_window(hWnd);
  if (!e) {
    SetLastError(1722);
    return FALSE;
  }
  if (!(uFlags & SWP_NOZORDER)) {
    if (hWndInsertAfter == HWND_TOPMOST || hWndInsertAfter == HWND_NOTOPMOST) {
      const bool top = hWndInsertAfter == HWND_TOPMOST;
      if (!SDL_SetWindowAlwaysOnTop(e->sdl, top)) { SetLastError(120); return FALSE; }
      if (top) e->exstyle |= 0x8u;
      else e->exstyle &= ~0x8u;
    }
    if (!(uFlags & SWP_NOACTIVATE)) SDL_RaiseWindow(e->sdl);
  }
  if (!(uFlags & SWP_NOMOVE)) {
    if (!SDL_SetWindowPosition(e->sdl, X, Y)) { SetLastError(120); return FALSE; }
    e->x = X; e->y = Y;
    enqueue_msg(WM_MOVE, 0, pack_point(X, Y), POINT{X, Y}, hWnd);
  }
  if (!(uFlags & SWP_NOSIZE)) {
    if (!SDL_SetWindowSize(e->sdl, cx, cy) || !SDL_SyncWindow(e->sdl)) {
      SetLastError(120); return FALSE;
    }
    SDL_GetWindowSize(e->sdl, &e->w, &e->h);
    e->dirty_paint = !(uFlags & SWP_NOREDRAW);
    enqueue_msg(WM_SIZE, 0, pack_point(cx, cy), POINT{cx, cy}, hWnd);
  }
  if (uFlags & SWP_SHOWWINDOW) ShowWindow(hWnd, SW_SHOWNORMAL);
  if (uFlags & SWP_HIDEWINDOW) ShowWindow(hWnd, SW_HIDE);
  return TRUE;
}

LONG WINAPI GetWindowLongA(HWND hWnd, int nIndex) {
  WindowEntry* e = find_window(hWnd);
  if (!e) {
    SetLastError(140);
    return 0;
  }
  switch (nIndex) {
  case GWL_STYLE:
    return (LONG)e->style;
  case GWL_EXSTYLE:
    return (LONG)e->exstyle;
    default:
    SetLastError(140);
    return 0;
  }
}

LONG WINAPI SetWindowLongA(HWND hWnd, int nIndex, LONG dwNewLong) {
  WindowEntry* e = find_window(hWnd);
  if (!e) {
    SetLastError(140);
    return FALSE;
  }
  switch (nIndex) {
  case GWL_STYLE: {
    const UINT old = e->style;
    e->style = (UINT)dwNewLong;
    if (bool(e->style & WS_VISIBLE) != e->visible)
      ShowWindow(hWnd, (e->style & WS_VISIBLE) ? SW_SHOWNORMAL : SW_HIDE);
    return (LONG)old;
  }
  case GWL_EXSTYLE: {
    const UINT old = e->exstyle;
    e->exstyle = (UINT)dwNewLong;
    return (LONG)old;
  }
  default:
    SetLastError(140);
    return FALSE;
  }
}

BOOL WINAPI AdjustWindowRect(LPRECT lpRect, DWORD dwStyle, BOOL bMenu) {
  return AdjustWindowRectEx(lpRect, dwStyle, bMenu, 0);
}

BOOL WINAPI AdjustWindowRectEx(LPRECT lpRect, DWORD dwStyle, BOOL bMenu,
                               DWORD dwExStyle) {
  (void)dwStyle;
  (void)dwExStyle;
  if (!lpRect)
    return FALSE;
  const WindowEntry* e = g_primary ? find_window(reinterpret_cast<HWND>(g_primary))
                                   : nullptr;
  if (!e)
    return TRUE; // no measured decorations yet: rect passes through unchanged
  lpRect->left -= (LONG)e->borders.left;
  lpRect->top -= (LONG)e->borders.top;
  lpRect->right += (LONG)e->borders.right;
  lpRect->bottom += (LONG)e->borders.bottom;
  if (bMenu)
    lpRect->top -= 18L; // menu bar height is not modelled; explicit estimate
  return TRUE;
}

BOOL WINAPI InvalidateRect(HWND hWnd, const RECT* lpRect, BOOL bErase) {
  (void)lpRect;
  (void)bErase;
  WindowEntry* e = hWnd ? find_window(hWnd) : nullptr;
  if (!hWnd && g_primary)
    e = find_window(reinterpret_cast<HWND>(g_primary));
  if (e) {
    e->dirty_paint = true;
    return TRUE;
  }
  SetLastError(1722);
  return FALSE;
}

static bool desktop_bounds_rect(RECT* out) {
  SDL_Rect r;
  if (!ensure_video_subsystem() || !SDL_GetDisplayBounds(SDL_GetPrimaryDisplay(), &r))
    return false;
  out->left = r.x;
  out->top = r.y;
  out->right = r.x + r.w;
  out->bottom = r.y + r.h;
  return true;
}

BOOL WINAPI GetClientRect(HWND hWnd, LPRECT out) {
  if (!out) { SetLastError(87); return FALSE; }
  if (is_desktop_handle(hWnd)) {
    RECT bounds{};
    if (!desktop_bounds_rect(&bounds)) { SetLastError(120); return FALSE; }
    *out = RECT{0, 0, bounds.right - bounds.left, bounds.bottom - bounds.top};
    return TRUE;
  }
  auto* entry = find_window(hWnd);
  if (!entry) { SetLastError(1400); return FALSE; }
  int width = 0, height = 0;
  if (!SDL_GetWindowSize(entry->sdl, &width, &height)) { SetLastError(120); return FALSE; }
  *out = RECT{0, 0, width, height};
  return TRUE;
}

BOOL WINAPI GetWindowRect(HWND hWnd, LPRECT lpRect) {
  if (!lpRect)
    return FALSE;
  if (is_desktop_handle(hWnd)) {
    RECT r{};
    if (desktop_bounds_rect(&r)) {
      lpRect->left = r.left;
      lpRect->top = r.top;
      lpRect->right = r.right;
      lpRect->bottom = r.bottom;
      return TRUE;
    }
    SetLastError((DWORD)120); // SDL3 3.2 exposes only SDL_GetError text; use a stable marker code
    return FALSE;
  }
  WindowEntry* e = find_window(hWnd);
  if (!e)
    return FALSE;
  lpRect->left = e->x;
  lpRect->top = e->y;
  lpRect->right = e->x + e->w;
  lpRect->bottom = e->y + e->h;
  return TRUE;
}

HWND WINAPI GetDesktopWindow(void) { return (HWND)g_desktop; }

BOOL WINAPI ClientToScreen(HWND hWnd, LPPOINT lpPoint) {
  WindowEntry* e = find_window(hWnd);
  if (!e || !lpPoint)
    return FALSE;
  lpPoint->x += e->x;
  lpPoint->y += e->y;
  return TRUE;
}

BOOL WINAPI ScreenToClient(HWND hWnd, LPPOINT lpPoint) {
  WindowEntry* e = find_window(hWnd);
  if (!e || !lpPoint)
    return FALSE;
  lpPoint->x -= e->x;
  lpPoint->y -= e->y;
  return TRUE;
}


BOOL WINAPI PeekMessageA(MSG* lpMsg, HWND hWnd, UINT wMsgFilterMin,
                         UINT wMsgFilterMax, UINT wNowait) {
  poll_and_queue();
  MSG m{};
  if (wNowait == PM_REMOVE) {
    bool found = false;
    for (auto it = g_msgs.begin(); it != g_msgs.end(); ++it) {
      const MSG& candidate = *it;
      if (hWnd && !is_desktop_handle(hWnd) && candidate.hwnd != hWnd)
        continue;
      if (!((wMsgFilterMin == 0 && wMsgFilterMax == 0) ||
            (candidate.message >= wMsgFilterMin &&
             candidate.message <= wMsgFilterMax)))
        continue;
      m = candidate;
      g_msgs.erase(it);
      found = true;
      break;
    }
    if (!found)
      return FALSE;
    if (lpMsg)
      *lpMsg = m;
    return TRUE;
  }
  if (!queued_match(&m, hWnd, wMsgFilterMin, wMsgFilterMax))
    return FALSE;
  if (lpMsg)
    *lpMsg = m;
  return TRUE;
}

BOOL WINAPI GetMessageA(MSG* lpMsg, HWND hWnd, UINT wMsgFilterMin,
                        UINT wMsgFilterMax) {
  for (;;) {
    poll_and_queue();
    MSG m{};
    if (take_queued(&m, hWnd, wMsgFilterMin, wMsgFilterMax)) {
      if (lpMsg)
        *lpMsg = m;
      if (m.message == WM_QUIT)
        return FALSE; // Win32: GetMessage returns 0 for WM_QUIT
      return TRUE;
    }
    SDL_Delay(10);
  }
}

BOOL WINAPI TranslateMessage(const MSG* message) {
  if (!message || (message->message != WM_KEYDOWN && message->message != WM_SYSKEYDOWN))
    return FALSE;
  const auto key = static_cast<WORD>(message->wParam);
  // SDL text input produces printable Unicode independently. Only controls
  // which SDL does not put in TEXT_INPUT are synthesized from key messages.
  auto* entry = find_window(message->hwnd);
  const bool textActive = entry && SDL_TextInputActive(entry->sdl);
  if (textActive && key != kVK_BACK && key != kVK_TAB && key != kVK_RETURN)
    return TRUE;
  const WORD character = char_from_vk(key, vk_shift_down());
  if (!character) return FALSE;
  enqueue_msg(WM_CHAR, character, 0, POINT{}, message->hwnd);
  return TRUE;
}

LRESULT WINAPI DispatchMessageA(const MSG* lpMsg) {
  struct EditingCleanup {
    unsigned ticket;
    ~EditingCleanup() { if (ticket) editing_events.erase(ticket); }
  } cleanup{lpMsg && lpMsg->message == fl_port::TextEditingMessage
              ? static_cast<unsigned>(lpMsg->wParam) : 0};
  if (!lpMsg)
    return 0;
  HWND target = lpMsg->hwnd;
  WindowEntry* e = target ? find_window(target) : nullptr;
  if (e && e->wndproc) {
    const LRESULT r =
        e->wndproc(target, lpMsg->message, lpMsg->wParam, lpMsg->lParam);
    // The window (SDL object, Vulkan surface, geometry) was valid inside the
    // callback above; only now may the deferred teardown run.
    if (lpMsg->message == WM_NCDESTROY && e->pending_destroy &&
        !e->destroy_in_call)
      finish_pending_destroy(e);
    return r;
  }
  if (!target && g_primary) {
    e = find_window(reinterpret_cast<HWND>(g_primary));
    if (e && e->wndproc)
      return e->wndproc(reinterpret_cast<HWND>(e->sdl), lpMsg->message,
                        lpMsg->wParam, lpMsg->lParam);
  }
  return DefWindowProcA(target, lpMsg->message, lpMsg->wParam, lpMsg->lParam);
}

void WINAPI PostQuitMessage(int nExitCode) {
  enqueue_msg(WM_QUIT, (WPARAM)(DWORD)nExitCode, 0, POINT{},
              g_focus ? reinterpret_cast<HWND>(g_focus)
                      : (g_primary ? reinterpret_cast<HWND>(g_primary) : nullptr));
}

BOOL WINAPI SetWindowTextA(HWND hWnd, LPCSTR lpText) {
  WindowEntry* e = find_window(hWnd);
  if (!e)
    return FALSE;
  return SDL_SetWindowTitle(e->sdl, lpText ? lpText : "") ? TRUE : FALSE;
}

BOOL WINAPI SetWindowTextW(HWND hWnd, const wchar_t* lpText) {
  WindowEntry* e = find_window(hWnd);
  if (!e)
    return FALSE;
  std::string utf8;
  if (lpText) {
    for (const wchar_t* p = lpText; *p; ++p) {
      unsigned cp = (unsigned)*p;
      if (cp >= 0xD800u && cp <= 0xDBFFu && p[1] >= 0xDC00u && p[1] <= 0xDFFFu) {
        cp = 0x10000u + ((cp - 0xD800u) << 10) + ((unsigned)p[1] - 0xDC00u);
        ++p;
      }
      if (cp < 0x80u)
        utf8.push_back((char)cp);
      else if (cp < 0x800u) {
        utf8.push_back((char)(0xC0u | (cp >> 6)));
        utf8.push_back((char)(0x80u | (cp & 0x3Fu)));
      } else if (cp < 0x10000u) {
        utf8.push_back((char)(0xE0u | (cp >> 12)));
        utf8.push_back((char)(0x80u | ((cp >> 6) & 0x3Fu)));
        utf8.push_back((char)(0x80u | (cp & 0x3Fu)));
      } else {
        utf8.push_back((char)(0xF0u | (cp >> 18)));
        utf8.push_back((char)(0x80u | ((cp >> 12) & 0x3Fu)));
        utf8.push_back((char)(0x80u | ((cp >> 6) & 0x3Fu)));
        utf8.push_back((char)(0x80u | (cp & 0x3Fu)));
      }
    }
  }
  return SDL_SetWindowTitle(e->sdl, utf8.c_str()) ? TRUE : FALSE;
}

HWND WINAPI GetFocus(void) {
  return g_focus ? reinterpret_cast<HWND>(g_focus) : nullptr;
}

HWND WINAPI GetForegroundWindow(void) {
  return g_foreground ? reinterpret_cast<HWND>(g_foreground) : nullptr;
}

HWND WINAPI SetFocus(HWND hWnd) {
  WindowEntry* e = find_window(hWnd);
  if (!e || (e->style & WS_DISABLED))
    return nullptr;
  if (g_focus && g_focus != e->sdl)
    enqueue_msg(WM_KILLFOCUS, 0, 0, POINT{},
                g_focus ? reinterpret_cast<HWND>(g_focus) : nullptr);
  g_focus = e->sdl;
  g_foreground = e->sdl;
  e->focused = true;
  set_text_input_for(g_focus);
  enqueue_msg(WM_SETFOCUS, 0, 0, POINT{}, hWnd);
  return hWnd;
}

BOOL WINAPI SetForegroundWindow(HWND hWnd) {
  WindowEntry* e = find_window(hWnd);
  if (!e || (e->style & WS_DISABLED)) {
    SetLastError(1722);
    return FALSE;
  }
  if (g_focus && g_focus != e->sdl)
    enqueue_msg(WM_KILLFOCUS, 0, 0, POINT{},
                g_focus ? reinterpret_cast<HWND>(g_focus) : nullptr);
  g_focus = e->sdl;
  g_foreground = e->sdl;
  e->focused = true;
  set_text_input_for(g_focus);
  enqueue_msg(WM_ACTIVATEAPP, 1, 0, POINT{}, hWnd);
  return TRUE;
}

BOOL WINAPI UpdateWindow(HWND hWnd) { return hWnd ? TRUE : FALSE; }

// Keyboard state ------------------------------------------------------------
SHORT WINAPI GetKeyState(int nVirtKey) {
  int n = 0;
  const bool* st = SDL_GetKeyboardState(&n);
  auto down_sc = [&](SDL_Scancode sc) {
    return sc >= 0 && sc < n && st[sc];
  };
  SDL_Keymod mod = 0;
  auto down_kc = [&](SDL_Keycode kc) {
    return down_sc(SDL_GetScancodeFromKey(kc, &mod));
  };
  // VK_NUMLOCK (0x90): Win32 GetKeyState returns the physical high bit OR'd
  // with the toggle low bit (alternates per press).  The toggle follows the
  // shim mirror maintained at WM_KEYDOWN delivery (poll_and_queue), matching
  // the Windows ordering where a press is fully reflected once the
  // application reads key messages; while the key is free the mirror
  // re-syncs with SDL's transport latch (covers externally toggled state).
  if (nVirtKey == VK_NUMLOCK)
  {
    const bool held = down_sc(SDL_SCANCODE_NUMLOCKCLEAR);
    const bool latch = (SDL_GetModState() & SDL_KMOD_NUM) != 0;
    if (!g_numlock_toggle.init)
    {
      g_numlock_toggle.init = true;
      g_numlock_toggle.mirror = latch;
    }
    if (!held)
      g_numlock_toggle.mirror = latch;
    return (SHORT)((held ? 0x8000 : 0) | (g_numlock_toggle.mirror ? 1 : 0));
  }
  const bool numlock = (SDL_GetModState() & SDL_KMOD_NUM) != 0;
  bool d = false;
  switch (nVirtKey) {
  case VK_SHIFT:
    d = down_kc(SDLK_LSHIFT) || down_kc(SDLK_RSHIFT);
    break;
  case VK_CONTROL:
    d = down_kc(SDLK_LCTRL) || down_kc(SDLK_RCTRL);
    break;
  case VK_MENU:
    d = down_kc(SDLK_LALT) || down_kc(SDLK_RALT);
    break;
  case 0x14: // VK_CAPITAL (not defined by compat)
  case 0x13: // VK_PAUSE
    d = false; // toggle bits are not modelled (SDL3 3.2 exposes no latch query)
    SetLastError(141);
    break;
  case kVK_F1:
  case kVK_F2:
  case kVK_F3:
  case kVK_F4:
  case kVK_F5:
  case kVK_F6:
  case kVK_F7:
  case kVK_F8:
  case kVK_F9:
  case kVK_F10:
  case kVK_F11:
  case kVK_F12:
    d = down_kc((SDL_Keycode)(SDLK_F1 + (nVirtKey - kVK_F1)));
    break;
  case kVK_LEFT:
    d = down_kc(SDLK_LEFT) || (!numlock && down_sc(SDL_SCANCODE_KP_4));
    break;
  case kVK_RIGHT:
    d = down_kc(SDLK_RIGHT) || (!numlock && down_sc(SDL_SCANCODE_KP_6));
    break;
  case kVK_UP:
    d = down_kc(SDLK_UP) || (!numlock && down_sc(SDL_SCANCODE_KP_8));
    break;
  case kVK_DOWN:
    d = down_kc(SDLK_DOWN) || (!numlock && down_sc(SDL_SCANCODE_KP_2));
    break;
  case kVK_RETURN:
    // Both Enter keys decode to VK_RETURN in poll_and_queue (KP_ENTER ->
    // VK_RETURN, NumLock-independent); GetKeyState must see either one.
    d = down_kc(SDLK_RETURN) || down_sc(SDL_SCANCODE_KP_ENTER);
    break;
  case kVK_TAB:
    d = down_kc(SDLK_TAB);
    break;
  case kVK_BACK:
    d = down_kc(SDLK_BACKSPACE);
    break;
  case kVK_SPACE:
    d = down_kc(SDLK_SPACE);
    break;
  case kVK_ESCAPE:
    d = down_kc(SDLK_ESCAPE);
    break;
  case kVK_HOME:
    d = down_kc(SDLK_HOME) || (!numlock && down_sc(SDL_SCANCODE_KP_7));
    break;
  case kVK_END:
    d = down_kc(SDLK_END) || (!numlock && down_sc(SDL_SCANCODE_KP_1));
    break;
  case kVK_PRIOR:
    d = down_kc(SDLK_PAGEUP) || (!numlock && down_sc(SDL_SCANCODE_KP_9));
    break;
  case kVK_NEXT:
    d = down_kc(SDLK_PAGEDOWN) || (!numlock && down_sc(SDL_SCANCODE_KP_3));
    break;
  case kVK_INSERT:
    d = down_kc(SDLK_INSERT) || (!numlock && down_sc(SDL_SCANCODE_KP_0));
    break;
  case kVK_DELETE:
    d = down_kc(SDLK_DELETE) || (!numlock && down_sc(SDL_SCANCODE_KP_PERIOD));
    break;
  case VK_CLEAR: // 0x0C: NumLock-off numpad 5 (winuser.h; 0x2F is VK_HELP).
    d = !numlock && down_sc(SDL_SCANCODE_KP_5);
    break;
  // Numpad VKs (winuser.h): digits/decimal exist only with NumLock on (the
  // NumLock-off meanings are the navigation VKs above, OR-in'd per latch);
  // operators are NumLock-independent.
  case 0x60: d = numlock && down_sc(SDL_SCANCODE_KP_0); break;
  case 0x61: d = numlock && down_sc(SDL_SCANCODE_KP_1); break;
  case 0x62: d = numlock && down_sc(SDL_SCANCODE_KP_2); break;
  case 0x63: d = numlock && down_sc(SDL_SCANCODE_KP_3); break;
  case 0x64: d = numlock && down_sc(SDL_SCANCODE_KP_4); break;
  case 0x65: d = numlock && down_sc(SDL_SCANCODE_KP_5); break;
  case 0x66: d = numlock && down_sc(SDL_SCANCODE_KP_6); break;
  case 0x67: d = numlock && down_sc(SDL_SCANCODE_KP_7); break;
  case 0x68: d = numlock && down_sc(SDL_SCANCODE_KP_8); break;
  case 0x69: d = numlock && down_sc(SDL_SCANCODE_KP_9); break;
  case VK_MULTIPLY: d = down_sc(SDL_SCANCODE_KP_MULTIPLY); break;
  case VK_ADD:      d = down_sc(SDL_SCANCODE_KP_PLUS); break;
  case VK_SEPARATOR: d = down_sc(SDL_SCANCODE_KP_COMMA); break;
  case VK_SUBTRACT: d = down_sc(SDL_SCANCODE_KP_MINUS); break;
  case VK_DECIMAL:  d = numlock && down_sc(SDL_SCANCODE_KP_PERIOD); break;
  case VK_DIVIDE:   d = down_sc(SDL_SCANCODE_KP_DIVIDE); break;
  default:
    if (nVirtKey >= ' ' && nVirtKey < 0x7F)
      d = down_kc((SDL_Keycode)nVirtKey);
    else
      SetLastError(141);
    break;
  }
  return (SHORT)(d ? 0x8000 : 0);
}

UINT WINAPI MapVirtualKeyA(UINT uCode, UINT uMapType) {
  if (uMapType != MAPVK_VK_TO_VSC) {
    SetLastError(87);
    return 0;
  }
  switch (uCode) {
  case VK_SHIFT: return SDL_SCANCODE_LSHIFT;
  case VK_CONTROL: return SDL_SCANCODE_LCTRL;
  case VK_MENU: return SDL_SCANCODE_LALT;
  case kVK_RETURN: return SDL_SCANCODE_RETURN;
  case kVK_TAB: return SDL_SCANCODE_TAB;
  case kVK_BACK: return SDL_SCANCODE_BACKSPACE;
  case kVK_SPACE: return SDL_SCANCODE_SPACE;
  case kVK_ESCAPE: return SDL_SCANCODE_ESCAPE;
  case kVK_LEFT: return SDL_SCANCODE_LEFT;
  case kVK_RIGHT: return SDL_SCANCODE_RIGHT;
  case kVK_UP: return SDL_SCANCODE_UP;
  case kVK_DOWN: return SDL_SCANCODE_DOWN;
  case kVK_HOME: return SDL_SCANCODE_HOME;
  case kVK_END: return SDL_SCANCODE_END;
  case kVK_PRIOR: return SDL_SCANCODE_PAGEUP;
  case kVK_NEXT: return SDL_SCANCODE_PAGEDOWN;
  case kVK_INSERT: return SDL_SCANCODE_INSERT;
  case kVK_DELETE: return SDL_SCANCODE_DELETE;
  default: break;
  }
  if (uCode >= kVK_F1 && uCode <= kVK_F12)
    return SDL_SCANCODE_F1 + (uCode - kVK_F1);
  SDL_Keycode key = static_cast<SDL_Keycode>(uCode);
  if (key >= 'A' && key <= 'Z') key += 'a' - 'A';
  SDL_Keymod mod = 0;
  const SDL_Scancode sc = SDL_GetScancodeFromKey(key, &mod);
  return sc >= 0 ? (UINT)sc : 0;
}

int WINAPI GetKeyNameTextW(LONG lParam, LPWSTR lpString, int cchSize) {
  if (!lpString || cchSize <= 0) {
    SetLastError(87);
    return 0;
  }
  lpString[0] = L'\0';
  const auto scancode = static_cast<SDL_Scancode>((static_cast<UINT>(lParam) >> 16) & 0xffu);
  const char* name = nullptr;
  switch (scancode) {
  case SDL_SCANCODE_LSHIFT: case SDL_SCANCODE_RSHIFT: name = "Shift"; break;
  case SDL_SCANCODE_LCTRL: case SDL_SCANCODE_RCTRL: name = "Ctrl"; break;
  case SDL_SCANCODE_LALT: case SDL_SCANCODE_RALT: name = "Alt"; break;
  default: name = SDL_GetScancodeName(scancode); break;
  }
  if (!name || !name[0]) {
    SetLastError(87);
    return 0;
  }
  int written = 0;
  while (name[written] && written + 1 < cchSize) {
    lpString[written] = static_cast<unsigned char>(name[written]);
    ++written;
  }
  lpString[written] = L'\0';
  return written;
}

// Cursor state --------------------------------------------------------------
BOOL WINAPI ShowCursor(BOOL bShow) {
  if (bShow)
    ++g_cursor_show_count;
  else
    --g_cursor_show_count;
  g_cursor_visible = (g_cursor_show_count >= 0);
  if (ensure_video_subsystem()) {
    if (g_cursor_visible) SDL_ShowCursor();
    else SDL_HideCursor();
  }
  return g_cursor_show_count;
}

HCURSOR WINAPI GetCursor(void) { return g_current_cursor; }

HCURSOR WINAPI SetCursor(HCURSOR hCursor) {
  const auto previous = g_current_cursor;
  if (!ensure_video_subsystem()) return nullptr;
  if (hCursor && !SDL_SetCursor(reinterpret_cast<SDL_Cursor*>(hCursor))) {
    SetLastError(6); return nullptr;
  }
  g_current_cursor = hCursor;
  if (!hCursor) SDL_HideCursor();
  else if (g_cursor_visible) SDL_ShowCursor();
  return previous;
}

HCURSOR WINAPI LoadCursorA(HINSTANCE hInstance, LPCSTR lpCursorName) {
  if (hInstance || reinterpret_cast<std::uintptr_t>(lpCursorName) != 32512) {
    SetLastError(120); return nullptr;
  }
  if (!ensure_video_subsystem()) return nullptr;
  return reinterpret_cast<HCURSOR>(SDL_GetDefaultCursor());
}

BOOL WINAPI GetCursorPos(LPPOINT lpPoint) {
  if (!lpPoint)
    return FALSE;
  float x = 0.f, y = 0.f;
  SDL_GetGlobalMouseState(&x, &y);
  lpPoint->x = (LONG)x;
  lpPoint->y = (LONG)y;
  return TRUE;
}

BOOL WINAPI SetCursorPos(int X, int Y) {
  if (!g_primary)
    return FALSE;
  int wx = 0, wy = 0;
  if (SDL_GetWindowPosition(g_primary, &wx, &wy)) {
    SDL_WarpMouseInWindow(g_primary, X - wx, Y - wy);
    return TRUE;
  }
  SetLastError((DWORD)120); // SDL3 3.2 exposes only SDL_GetError text; use a stable marker code
  return FALSE;
}

BOOL WINAPI GetCursorInfo(PCURSORINFO pci) {
  if (!pci)
    return FALSE;
  pci->cbSize = sizeof(CURSORINFO);
  pci->flags = g_cursor_visible ? 1u : 0u;
  pci->hCursor = g_current_cursor;
  GetCursorPos(&pci->ptScreenPos);
  return TRUE;
}

UINT WINAPI GetDoubleClickTime(void) { return 500; }

// Screen metrics ------------------------------------------------------------
int WINAPI GetSystemMetrics(int nIndex) {
  SDL_Rect r{};
  switch (nIndex) {
  case 0: // SM_CXSCREEN
    if (ensure_video_subsystem() && SDL_GetDisplayBounds(SDL_GetPrimaryDisplay(), &r))
      return r.w;
    SetLastError((DWORD)120); // SDL3 3.2 exposes only SDL_GetError text; use a stable marker code
    return 0;
  case 1: // SM_CYSCREEN
    if (ensure_video_subsystem() && SDL_GetDisplayBounds(SDL_GetPrimaryDisplay(), &r))
      return r.h;
    SetLastError((DWORD)120); // SDL3 3.2 exposes only SDL_GetError text; use a stable marker code
    return 0;
  default:
    SetLastError(141);
    return 0;
  }
}

// Menu/resources/heap helpers kept from the bring-up layer (unchanged).
HMENU WINAPI LoadMenuA(HINSTANCE hInstance, LPCSTR lpMenuName) {
  (void)hInstance;
  (void)lpMenuName;
  SetLastError(32); // menus are not modelled here
  return nullptr;
}
HMENU WINAPI GetMenu(HWND hWnd) {
  WindowEntry* e = find_window(hWnd);
  return e ? e->menu : nullptr;
}
HACCEL WINAPI LoadAcceleratorsA(HINSTANCE hInstance, LPCSTR lpTableName) {
  (void)hInstance;
  (void)lpTableName;
  SetLastError(32); // accelerator tables are loaded by RegisterAcceleratorGroup
  return nullptr;
}
int WINAPI LoadStringA(HINSTANCE hInstance, UINT uID, LPSTR lpBuffer,
                       int cchBufferMax) {
  (void)hInstance;
  (void)uID;
  if (lpBuffer && cchBufferMax > 0)
    lpBuffer[0] = '\0';
  SetLastError(32); // resource strings come from the native resource module
  return 0;
}
HICON WINAPI LoadIconA(HINSTANCE hInstance, LPCSTR lpIconName) {
  (void)hInstance;
  (void)lpIconName;
  return nullptr;
}




LONG WINAPI RegDeleteKeyA(HKEY hKey, LPCSTR lpSubKey) {
  using namespace fl_port_registry_detail;
  const std::string subkey = normalize_subkey(lpSubKey);
  std::string parent;
  if (subkey.empty() || !lookup_handle(hKey, parent)) return ERROR_INVALID_PARAMETER;
  switch (xdg().reg_delete_key(join_path(parent, subkey))) {
    case fl_port::RegistryKeyDeletion::Removed: return ERROR_SUCCESS;
    case fl_port::RegistryKeyDeletion::Missing: return ERROR_FILE_NOT_FOUND;
    case fl_port::RegistryKeyDeletion::Failed: return ERROR_ACCESS_DENIED;
  }
  return ERROR_ACCESS_DENIED;
}
DWORD WINAPI FormatMessageA(DWORD dwFlags, LPCVOID lpSource, DWORD dwMessageId,
                            DWORD dwLanguageId, LPSTR lpBuffer, DWORD nSize,
                            va_list* Arguments) {
  (void)dwFlags;
  (void)lpSource;
  (void)dwMessageId;
  (void)dwLanguageId;
  (void)Arguments;
  if (lpBuffer && nSize)
    lpBuffer[0] = '\0';
  SetLastError(32);
  return 0;
}
HLOCAL WINAPI LocalFree(HLOCAL hMem) {
  free(hMem);
  return nullptr;
}
HANDLE WINAPI GetProcessHeap(void) { return (HANDLE)(std::uintptr_t)1; }
LPVOID WINAPI HeapAlloc(HANDLE hHeap, DWORD dwFlags, SIZE_T dwBytes) {
  (void)hHeap;
  (void)dwFlags;
  return malloc(dwBytes ? dwBytes : 1);
}
BOOL WINAPI HeapFree(HANDLE hHeap, DWORD dwFlags, LPVOID lpMem) {
  (void)hHeap;
  (void)dwFlags;
  free(lpMem);
  return TRUE;
}
BOOL WINAPI IsBadWritePtr(LPVOID lp, UINT_PTR ucb) {
  (void)lp;
  (void)ucb;
  return FALSE;
}

} // extern "C"

namespace fl_port {
std::optional<TextEditingEvent> take_text_editing(HWND window, unsigned ticket) {
  auto found = editing_events.find(ticket);
  if (found == editing_events.end() || found->second.window != window) return {};
  auto event = std::move(found->second.event);
  editing_events.erase(found);
  return event;
}
}
