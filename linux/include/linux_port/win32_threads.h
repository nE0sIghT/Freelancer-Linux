#pragma once

// Win32 threading/synchronization shim skeleton for Linux bring-up (#1).
// Win32 CRITICAL_SECTION is recursive; use PTHREAD_MUTEX_RECURSIVE.

#if defined(_WIN32)
#include <windows.h>
#else

#include "linux_port/win32_compat.h"

#include <pthread.h>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <thread>
#include <unordered_map>

using CRITICAL_SECTION = pthread_mutex_t;

inline void InitializeCriticalSection(CRITICAL_SECTION* cs) {
  if (!cs) return;
  pthread_mutexattr_t attr;
  pthread_mutexattr_init(&attr);
  pthread_mutexattr_settype(&attr, PTHREAD_MUTEX_RECURSIVE);
  pthread_mutex_init(cs, &attr);
  pthread_mutexattr_destroy(&attr);
}

inline BOOL InitializeCriticalSectionAndSpinCount(CRITICAL_SECTION* cs, DWORD /*dwSpinCount*/) {
  InitializeCriticalSection(cs);
  return TRUE;
}

inline BOOL TryEnterCriticalSection(CRITICAL_SECTION* cs) {
  return (cs && pthread_mutex_trylock(cs) == 0) ? TRUE : FALSE;
}

inline void DeleteCriticalSection(CRITICAL_SECTION* cs) {
  if (cs) pthread_mutex_destroy(cs);
}

inline void EnterCriticalSection(CRITICAL_SECTION* cs) {
  if (cs) pthread_mutex_lock(cs);
}

inline void LeaveCriticalSection(CRITICAL_SECTION* cs) {
  if (cs) pthread_mutex_unlock(cs);
}

using LPTHREAD_START_ROUTINE = DWORD (WINAPI*)(LPVOID);
#ifndef CREATE_SUSPENDED
#define CREATE_SUSPENDED 0x00000004
#endif
#ifndef THREAD_PRIORITY_HIGHEST
#define THREAD_PRIORITY_HIGHEST 2
#endif
HANDLE CreateThread(void*, SIZE_T, LPTHREAD_START_ROUTINE, LPVOID, DWORD, DWORD*);
HANDLE CreateThread(void*, SIZE_T, LPTHREAD_START_ROUTINE, LPVOID, DWORD, unsigned long*);
HANDLE CreateThread(void*, SIZE_T, LPTHREAD_START_ROUTINE, LPVOID, DWORD, std::nullptr_t);
DWORD ResumeThread(HANDLE);
BOOL SetThreadPriority(HANDLE, int);
BOOL fl_port_close_handle_if_thread(HANDLE);
DWORD TlsAlloc();
BOOL TlsFree(DWORD);
LPVOID TlsGetValue(DWORD);
BOOL TlsSetValue(DWORD, LPVOID);
#endif // !_WIN32
