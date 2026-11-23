// Native OS layer for the existing IME UI classes. Editing buffers and their
// public vtables remain in the original imeui sources; SDL supplies composition
// events and owns the desktop candidate popup. Committed text follows WM_CHAR.
#include "ImeUiCore.h"
#include "linux_port/text_input.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <codecvt>
#include <locale>
#include <string>

PFN_DRAWRECT GDrawRect = nullptr;
PFN_DRAWFAN GDrawFan = nullptr;
PFN_SENDCHAR GSendChar = nullptr;
PFN_SENDKEY GSendKey = nullptr;

namespace {
struct State {
    HWND window = nullptr;
    bool initialized = false, enabled = false, inactive = false, insert = true;
    DWORD level = 2;
    int x = 0, y = 0, width = 0, height = 0;
    int selection = 0, selectionLength = 0;
    std::wstring preedit;
    CImeUiFont_Base* font = nullptr;
    RECT bounds{};
    IMEUI_APPEARANCE appearance{};
} state;
SDL_Window* live_window() {
    return state.window && IsWindow(state.window) && state.window != GetDesktopWindow()
        ? reinterpret_cast<SDL_Window*>(state.window) : nullptr;
}
void update_area() {
    if (auto* window = live_window()) {
        SDL_Rect area{state.x, state.y, 1, 16};
        if (state.font) {
            int width = 0, height = 0;
            state.font->GetTextExtent(L"M", &width, &height);
            area.h = std::max(1, height);
        }
        if (!SDL_SetTextInputArea(window, &area, 0)) SetLastError(120);
    }
}
}

bool ImeUi_Initialize(HWND window, bool disabled) {
    ImeUi_Uninitialize();
    if (!window || !IsWindow(window) || window == GetDesktopWindow()) return false;
    auto* native = reinterpret_cast<SDL_Window*>(window);
    // The existing game font renders preedit. The desktop input method renders
    // candidates; no Windows IMM/TSF objects or language bar are instantiated.
    SDL_SetHint(SDL_HINT_IME_IMPLEMENTED_UI, "composition");
    if (!disabled && !SDL_StartTextInput(native)) return false;
    state.window = window;
    state.initialized = true;
    state.enabled = !disabled;
    return true;
}
void ImeUi_Uninitialize() {
    if (auto* window = live_window()) {
        SDL_ClearComposition(window);
        SDL_StopTextInput(window);
    }
    state = State{};
}
void ImeUi_SetState(bool enabled) {
    auto* window = live_window();
    if (!state.initialized || !window) return;
    if (enabled && !SDL_StartTextInput(window)) { SetLastError(120); return; }
    if (!enabled) {
        SDL_ClearComposition(window);
        SDL_StopTextInput(window);
        state.preedit.clear();
        state.font = nullptr;
    }
    state.enabled = enabled;
}
DWORD ImeUi_GetState() { return state.initialized && state.enabled && !state.inactive ? 1 : 0; }
void ImeUi_SetSupportLevel(DWORD level) {
    if (level > 3) { SetLastError(87); return; }
    state.level = level;
}
DWORD ImeUi_GetSupportLevel() { return state.level; }
void ImeUi_SetAppearance(const IMEUI_APPEARANCE* appearance) {
    if (appearance) state.appearance = *appearance;
}
void ImeUi_GetAppearance(IMEUI_APPEARANCE* appearance) {
    if (appearance) *appearance = state.appearance;
}
void ImeUi_SetInsertMode(bool insert) { state.insert = insert; }
bool ImeUi_GetInsertMode() { return state.insert; }
bool ImeUi_IgnoreHotKey(const MSG* message) {
    if (!message || !ImeUi_GetState() || state.preedit.empty() ||
        message->message != WM_KEYDOWN) return false;
    // Navigation and confirmation belong to the composing input method. SDL
    // delivers the resulting editing/commit event separately in queue order.
    switch (message->wParam) {
    case VK_BACK: case VK_DELETE: case VK_LEFT: case VK_RIGHT:
    case VK_UP: case VK_DOWN: case VK_HOME: case VK_END:
    case VK_RETURN: case VK_ESCAPE: case VK_SPACE: return true;
    default: return false;
    }
}
void ImeUi_SetCaretPosition(int x, int y) { state.x = x; state.y = y; update_area(); }
void ImeUi_SetFontAppearance(CImeUiFont_Base* font, unsigned color, const RECT* rect) {
    state.font = font;
    if (rect) state.bounds = *rect;
    if (font) font->SetColor(color);
    update_area();
}
bool ImeUi_IsCompositionEmpty() { return state.preedit.empty(); }
bool ImeUi_IsSendingKey() { return false; } // No synthetic key injection on the SDL path.
void ImeUi_SetMessageWindow(HWND window) {
    if (window == state.window) return;
    if (window && (!IsWindow(window) || window == GetDesktopWindow())) { SetLastError(1400); return; }
    const bool enabled = state.enabled;
    ImeUi_Uninitialize();
    if (window) ImeUi_Initialize(window, !enabled);
}
void ImeUi_SetActive(bool inactive) {
    state.inactive = inactive;
    if (inactive) ImeUi_FinalizeString(false);
}
void ImeUi_SetScreenSize(int width, int height) { state.width = width; state.height = height; }
void ImeUi_FinalizeString(bool) {
    // SDL has a cancel operation, but no force-commit operation. Never turn
    // unconfirmed preedit into committed text on focus loss.
    if (auto* window = live_window()) SDL_ClearComposition(window);
    state.preedit.clear();
    state.selection = state.selectionLength = 0;
}
void ImeUi_Render(bool composition, bool) {
    if (!composition || !ImeUi_GetState() || !state.font || state.preedit.empty()) return;
    state.font->SetColor((state.appearance.CompositionInputColor & 0xffffffu) |
                        (unsigned(state.appearance.CompositionAlpha) << 24));
    state.font->SetPosition(state.x, state.y);
    state.font->Draw(state.preedit.c_str());
}
int ImeUi_ProcessMessage(HWND window, UINT message, WPARAM parameter, LPARAM, BOOL* handled) {
    if (!handled) return 0;
    *handled = FALSE;
    if (message != fl_port::TextEditingMessage) return 0;
    auto editing = fl_port::take_text_editing(window, static_cast<unsigned>(parameter));
    if (!editing || window != state.window || !ImeUi_GetState()) return 0;
    try {
        std::wstring_convert<std::codecvt_utf8<wchar_t>> converter;
        state.preedit = converter.from_bytes(editing->utf8);
        state.selection = std::clamp(editing->start, 0, static_cast<int>(state.preedit.size()));
        state.selectionLength = std::clamp(editing->length, 0,
            static_cast<int>(state.preedit.size()) - state.selection);
        *handled = TRUE;
    } catch (const std::range_error&) { SetLastError(87); }
    return 0;
}
DWORD ImeUi_GetCodePage() { return 1200; } // Explicit UTF-16 message/buffer boundary.
