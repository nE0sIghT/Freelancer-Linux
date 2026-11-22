#pragma once
#include "linux_port/win32_user.h"

#define ETO_CLIPPED 0x0004
#define LR_LOADFROMFILE 0x0010
#define LR_CREATEDIBSECTION 0x2000
#define SRCCOPY 0x00CC0020
#define OPAQUE 2

extern "C" {
BOOL WINAPI GetTextExtentPoint32W(HDC, LPCWSTR, int, LPSIZE);
BOOL WINAPI GetTextExtentExPointW(HDC, LPCWSTR, int, int, LPINT, LPINT, LPSIZE);
BOOL WINAPI OffsetRect(LPRECT, int, int);
HRGN WINAPI CreateRectRgn(int, int, int, int);
HRGN WINAPI CreateRectRgnIndirect(const RECT*);
int WINAPI GetClipRgn(HDC, HRGN);
int WINAPI GetRgnBox(HRGN, LPRECT);
BOOL WINAPI StretchBlt(HDC, int, int, int, int, HDC, int, int, int, int, DWORD);
}
