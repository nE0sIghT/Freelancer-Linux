#pragma once
// Port-side glue between the SDL3 window pump and the DirectInput8 mouse
// provider. The pump reports each SDL mouse event to the provider exactly once
// (single event source; the provider never consumes SDL events itself, so
// nothing is stolen from the window message pump).

#include <SDL3/SDL.h>

#if defined(__cplusplus)
extern "C" {
#endif

void win32_dinput_note_event(const SDL_Event* ev);

#if defined(__cplusplus)
}
#endif
