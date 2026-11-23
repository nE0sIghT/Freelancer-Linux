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

#include <SDL3/SDL.h>

#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <deque>
#include <string>
#include <vector>
#include <algorithm>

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
std::deque<WORD> g_text_units; // queued UTF-16 units awaiting TranslateMessage
HWND g_pending_char_hwnd = nullptr; // WM_KEYDOWN whose WM_CHAR waits for a later
                                    // SDL text event (Win32 keeps the pair 1:1;
                                    // no synthesis when SDL text input is active)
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
  SDL_DestroyWindow(sdl);
  delete e;
  release_video_subsystem_if_owned();
}

// Translate one poll sweep of SDL events into Win32 MSG records.
static void poll_and_queue() {
  SDL_Event ev;
  while (SDL_PollEvent(&ev)) {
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
    case SDL_EVENT_TEXT_INPUT: {
      // UTF-8 -> UTF-16 units (surrogate pairs queued as two WM_CHAR units).
      std::vector<WORD> units;
      const char* s = ev.text.text;
      while (*s) {
        unsigned cp;
        if ((unsigned char)s[0] < 0x80) {
          cp = (unsigned char)*s++;
        } else if (((unsigned char)s[0] & 0xE0) == 0xC0) {
          cp = ((unsigned char)s[0] & 0x1Fu) << 6 | ((unsigned char)s[1] & 0x3Fu);
          s += 2;
        } else if (((unsigned char)s[0] & 0xF0) == 0xE0) {
          cp = ((unsigned char)s[0] & 0x0Fu) << 12 | ((unsigned char)s[1] & 0x3Fu) << 6 |
               ((unsigned char)s[2] & 0x3Fu);
          s += 3;
        } else {
          cp = ((unsigned char)s[0] & 0x07u) << 18 | ((unsigned char)s[1] & 0x3Fu) << 12 |
               ((unsigned char)s[2] & 0x3Fu) << 6 | ((unsigned char)s[3] & 0x3Fu);
          s += 4;
          if (cp > 0xFFFFu) {
            cp -= 0x10000u;
            units.push_back((WORD)(0xD800u + (cp >> 10)));
            cp = 0xDC00u + (cp & 0x3FFu);
          }
        }
        if (cp <= 0xFFFFu)
          units.push_back((WORD)cp);
      }
      // A WM_KEYDOWN whose TranslateMessage deferred its WM_CHAR because the
      // SDL text event arrives in a later poll receives it here, tied to that
      // keydown's window. Remaining units fall through to the queue.
      if (g_pending_char_hwnd && !units.empty()) {
        if (find_window(g_pending_char_hwnd))
          enqueue_msg(WM_CHAR, (WPARAM)units.front(), 0, POINT{},
                      g_pending_char_hwnd);
        g_pending_char_hwnd = nullptr;
        units.erase(units.begin());
      }
      for (WORD u : units)
        g_text_units.push_back(u);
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
    case SDL_EVENT_QUIT:
      // SDL quit request: Win32 delivers an application close as SC_CLOSE
      // on the focused window (falling back to the primary game window).
      enqueue_msg(WM_SYSCOMMAND, (WPARAM)SC_CLOSE, 0, POINT{},
                  g_focus ? reinterpret_cast<HWND>(g_focus)
                          : (g_primary ? reinterpret_cast<HWND>(g_primary)
                                       : nullptr));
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

BOOL WINAPI TranslateMessage(const MSG* lpMsg) {
  if (!lpMsg)
    return FALSE;
  if (lpMsg->message != WM_KEYDOWN && lpMsg->message != WM_SYSKEYDOWN)
    return FALSE;
  WORD unit = 0;
  const bool text_active =
      g_text_win && lpMsg->hwnd &&
      find_window(lpMsg->hwnd) && find_window(lpMsg->hwnd)->sdl == g_text_win;
  if (!g_text_units.empty()) {
    unit = g_text_units.front();
    g_text_units.pop_front();
  } else if (!text_active) {
    // Legacy fallback only while SDL text input is not enabled for this
    // window (SDL's real text/IME path is the queue above; no duplication).
    unit = char_from_vk((WORD)lpMsg->wParam, vk_shift_down());
  } else {
    // Text event not yet delivered: defer (Win32 keeps the WM_KEYDOWN/WM_CHAR
    // pair 1:1). The TEXT_INPUT case in the pump will emit the WM_CHAR
    // connected to this keydown when the SDL text arrives.
    g_pending_char_hwnd = lpMsg->hwnd;
    return FALSE;
  }
  if (!unit)
    return FALSE;
  enqueue_msg(WM_CHAR, (WPARAM)unit, 0, POINT{}, lpMsg->hwnd);
  return TRUE;
}

LRESULT WINAPI DispatchMessageA(const MSG* lpMsg) {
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
  if (!e)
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
  if (!e) {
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
    d = down_kc(SDLK_LEFT);
    break;
  case kVK_RIGHT:
    d = down_kc(SDLK_RIGHT);
    break;
  case kVK_UP:
    d = down_kc(SDLK_UP);
    break;
  case kVK_DOWN:
    d = down_kc(SDLK_DOWN);
    break;
  case kVK_RETURN:
    d = down_kc(SDLK_RETURN);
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
    d = down_kc(SDLK_HOME);
    break;
  case kVK_END:
    d = down_kc(SDLK_END);
    break;
  case kVK_PRIOR:
    d = down_kc(SDLK_PAGEUP);
    break;
  case kVK_NEXT:
    d = down_kc(SDLK_PAGEDOWN);
    break;
  case kVK_INSERT:
    d = down_kc(SDLK_INSERT);
    break;
  case kVK_DELETE:
    d = down_kc(SDLK_DELETE);
    break;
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
  (void)uMapType;
  SDL_Keymod mod = 0;
  const SDL_Scancode sc = SDL_GetScancodeFromKey((SDL_Keycode)uCode, &mod);
  return sc >= 0 ? (UINT)sc : 0;
}

int WINAPI GetKeyNameTextW(LONG lParam, LPWSTR lpString, int cchSize) {
  (void)lParam;
  if (lpString && cchSize > 0)
    lpString[0] = L'\0';
  SetLastError(32); // ERROR_INVALID_ARGUMENT? explicit not-implemented marker
  return 0;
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
  (void)hKey;
  (void)lpSubKey;
  SetLastError(32);
  return 0;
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
