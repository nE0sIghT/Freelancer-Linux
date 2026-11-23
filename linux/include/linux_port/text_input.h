#pragma once
#include "linux_port/win32_compat.h"
#include <optional>
#include <string>

namespace fl_port {
// Private native message, deliberately separate from Windows IMM flags. Each
// queued editing snapshot belongs to one window and lives through dispatch.
constexpr UINT TextEditingMessage = 0x817b;
struct TextEditingEvent {
    std::string utf8;
    int start;
    int length;
};
std::optional<TextEditingEvent> take_text_editing(HWND window, unsigned ticket);
}
