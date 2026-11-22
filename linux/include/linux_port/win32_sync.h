#pragma once
#include "linux_port/win32_compat.h"
#include "linux_port/win32_threads.h"
#ifndef INFINITE
#define INFINITE 0xffffffffu
#endif
#ifndef WAIT_OBJECT_0
#define WAIT_OBJECT_0 0u
#define WAIT_TIMEOUT 258u
#define WAIT_FAILED 0xffffffffu
#endif
#ifndef MAXIMUM_WAIT_OBJECTS
#define MAXIMUM_WAIT_OBJECTS 64
#endif
HANDLE CreateEventA(void*, BOOL, BOOL, const char*);
BOOL SetEvent(HANDLE);
BOOL ResetEvent(HANDLE);
DWORD WaitForSingleObject(HANDLE, DWORD);
DWORD WaitForMultipleObjects(DWORD, const HANDLE*, BOOL, DWORD);
BOOL fl_port_close_handle_if_event(HANDLE);
BOOL fl_port_is_event_handle(HANDLE);
