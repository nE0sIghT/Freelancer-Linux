#ifndef _SHLOBJ_H
#define _SHLOBJ_H
#include "linux_port/win32_compat.h"
#include "linux_port/win32_time.h"
#define CSIDL_FLAG_CREATE 0x8000
#define CSIDL_LOCAL_APPDATA 0x001c
#define CSIDL_PERSONAL 0x0005
#define CSIDL_MYPICTURES 0x0027
inline int SHGetFolderPathA(void*, int, void*, int, char* dest) {
  if (dest) dest[0] = '\0';
  return 0;
}
#define _strdup strdup
#define _wcsdup wcsdup
struct _FILETIME : FILETIME {};
#define MsgWaitForMultipleObjects(a,b,c,d,e) (0)
#endif
