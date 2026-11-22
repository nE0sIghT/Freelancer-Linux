#pragma once

// Win32 timing shim skeleton for Linux bring-up (#1).

#if defined(_WIN32)
#include <windows.h>
#else

#include "linux_port/win32_compat.h"
#include "linux_port/win32_file.h"
#include "linux_port/winpr_bridge.h"

#include <chrono>
#include <cstdint>
#include <thread>

struct _SYSTEMTIME {
  WORD wYear, wMonth, wDayOfWeek, wDay;
  WORD wHour, wMinute, wSecond, wMilliseconds;
};
using SYSTEMTIME = _SYSTEMTIME;
static_assert(sizeof(SYSTEMTIME) == 16, "Win32 calendar value layout");

inline void GetSystemTime(SYSTEMTIME* value) {
  if (!value) { SetLastError(87); return; }
  fl_system_time(value, 0);
}

inline void GetLocalTime(SYSTEMTIME* value) {
  if (!value) { SetLastError(87); return; }
  fl_system_time(value, 1);
}

inline BOOL SystemTimeToFileTime(const SYSTEMTIME* input, FILETIME* output) {
  if (!input || !output) { SetLastError(87); return FALSE; }
  // WinPR 3.15 leaves this function unimplemented. Compute Gregorian days directly,
  // without local timezone rules or the i686 time_t/2038 limitation.
  const unsigned year = input->wYear, month = input->wMonth;
  const bool leap = year % 4 == 0 && (year % 100 != 0 || year % 400 == 0);
  constexpr unsigned lengths[] = {31,28,31,30,31,30,31,31,30,31,30,31};
  if (year < 1601 || year > 30827 || month < 1 || month > 12 ||
      input->wDay < 1 || input->wDay > lengths[month - 1] + (month == 2 && leap) ||
      input->wHour > 23 || input->wMinute > 59 || input->wSecond > 59 ||
      input->wMilliseconds > 999) { SetLastError(87); return FALSE; }
  const auto daysBeforeYear = [](std::uint64_t y) {
    --y; return y * 365 + y / 4 - y / 100 + y / 400;
  };
  std::uint64_t days = daysBeforeYear(year) - daysBeforeYear(1601) + input->wDay - 1;
  for (unsigned m = 1; m < month; ++m) days += lengths[m - 1] + (m == 2 && leap);
  const std::uint64_t seconds = ((days * 24 + input->wHour) * 60 + input->wMinute) * 60 + input->wSecond;
  const std::uint64_t ticks = seconds * 10000000 + input->wMilliseconds * 10000ULL;
  output->dwLowDateTime = static_cast<DWORD>(ticks);
  output->dwHighDateTime = static_cast<DWORD>(ticks >> 32);
  return TRUE;
}

inline BOOL FileTimeToSystemTime(const FILETIME* input, SYSTEMTIME* output) {
  if (!input || !output) { SetLastError(87); return FALSE; }
  const std::uint64_t ticks = (std::uint64_t(input->dwHighDateTime) << 32) | input->dwLowDateTime;
  const std::uint64_t days = ticks / 864000000000ULL;
  const auto daysBeforeYear = [](std::uint64_t y) {
    --y; return y * 365 + y / 4 - y / 100 + y / 400;
  };
  const std::uint64_t base = daysBeforeYear(1601);
  if (days >= daysBeforeYear(30828) - base) { SetLastError(87); return FALSE; }
  unsigned low = 1601, high = 30828;
  while (low + 1 < high) {
    const unsigned mid = (low + high) / 2;
    if (daysBeforeYear(mid) - base <= days) low = mid;
    else high = mid;
  }
  unsigned remaining = static_cast<unsigned>(days - (daysBeforeYear(low) - base));
  const bool leap = low % 4 == 0 && (low % 100 != 0 || low % 400 == 0);
  constexpr unsigned lengths[] = {31,28,31,30,31,30,31,31,30,31,30,31};
  unsigned month = 1;
  while (remaining >= lengths[month - 1] + (month == 2 && leap)) {
    remaining -= lengths[month - 1] + (month == 2 && leap);
    ++month;
  }
  const std::uint64_t seconds = ticks / 10000000;
  *output = SYSTEMTIME{static_cast<WORD>(low), static_cast<WORD>(month),
    static_cast<WORD>((days + 1) % 7), static_cast<WORD>(remaining + 1),
    static_cast<WORD>((seconds / 3600) % 24), static_cast<WORD>((seconds / 60) % 60),
    static_cast<WORD>(seconds % 60), static_cast<WORD>((ticks % 10000000) / 10000)};
  return TRUE;
}

int GetTimeFormatA(unsigned locale, unsigned flags, const SYSTEMTIME* time,
                   const char* pattern, char* output, int capacity);
int GetDateFormatA(unsigned locale, unsigned flags, const SYSTEMTIME* time,
                   const char* pattern, char* output, int capacity);

inline DWORD GetTickCount() {
  using namespace std::chrono;
  static const auto start = steady_clock::now();
  const auto now = steady_clock::now();
  // DWORD wraparound is intentional (Win32 semantics, ~49.7 days).
  return static_cast<DWORD>(duration_cast<milliseconds>(now - start).count());
}

inline unsigned long long GetTickCount64() {
  using namespace std::chrono;
  static const auto start = steady_clock::now();
  const auto now = steady_clock::now();
  return static_cast<unsigned long long>(duration_cast<milliseconds>(now - start).count());
}

inline DWORD timeGetTime() { return GetTickCount(); }

inline void Sleep(DWORD dwMilliseconds) {
  std::this_thread::sleep_for(std::chrono::milliseconds(dwMilliseconds));
}

inline DWORD SleepEx(DWORD dwMilliseconds, BOOL /*bAlertable*/) {
  Sleep(dwMilliseconds);
  return 0; // 0 = timeout/wait completed (alertable APC semantics not modeled)
}

union LARGE_INTEGER {
  struct {
    DWORD LowPart;
    LONG  HighPart;
  };
  struct {
    DWORD LowPart;
    LONG  HighPart;
  } u;
  std::int64_t QuadPart;
};

union ULARGE_INTEGER {
  struct {
    DWORD LowPart;
    DWORD HighPart;
  };
  struct {
    DWORD LowPart;
    DWORD HighPart;
  } u;
  std::uint64_t QuadPart;
};

inline BOOL QueryPerformanceFrequency(LARGE_INTEGER* lpFrequency) {
  if (!lpFrequency) return FALSE;
  lpFrequency->QuadPart = 1000000000LL; // nanosecond ticks
  return TRUE;
}

inline BOOL QueryPerformanceCounter(LARGE_INTEGER* lpPerformanceCount) {
  if (!lpPerformanceCount) return FALSE;
  static const auto start = std::chrono::steady_clock::now();
  const auto now = std::chrono::steady_clock::now();
  lpPerformanceCount->QuadPart =
      std::chrono::duration_cast<std::chrono::nanoseconds>(now - start).count();
  return TRUE;
}

#endif // !_WIN32
