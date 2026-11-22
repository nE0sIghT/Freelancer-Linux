#pragma once
// Minimal <io.h> compatibility shim for compiling upstream Win32/MSVCRT-oriented
// sources in Linux harness TUs. Expand only as required by ported code.

#include "linux_port/path_util.h"
#include "linux_port/win32_file.h"

#include <cerrno>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <string>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

struct _finddata_t {
  unsigned attrib;
  std::int64_t time_create, time_access, time_write;
  std::uint32_t size;
  char name[260];
};

#define _A_NORMAL 0x00
#define _A_RDONLY 0x01
#define _A_HIDDEN 0x02
#define _A_SYSTEM 0x04
#define _A_SUBDIR 0x10
#define _A_ARCH 0x20

inline int fl_port_crt_find_error() {
  errno = GetLastError() == 5 ? EACCES : GetLastError() == 87 || GetLastError() == 6 ? EINVAL : ENOENT;
  return -1;
}

inline int fl_port_crt_find_data(const WIN32_FIND_DATAA& source, _finddata_t* output) {
  if (source.nFileSizeHigh) { errno = EOVERFLOW; return -1; }
  const auto timestamp = [](const FILETIME& t) -> std::int64_t {
    const std::uint64_t ticks = (std::uint64_t(t.dwHighDateTime) << 32) | t.dwLowDateTime;
    return ticks ? static_cast<std::int64_t>(ticks / 10000000) - 11644473600LL : -1;
  };
  output->attrib = source.dwFileAttributes & 0x37;
  output->time_create = timestamp(source.ftCreationTime);
  output->time_access = timestamp(source.ftLastAccessTime);
  output->time_write = timestamp(source.ftLastWriteTime);
  output->size = source.nFileSizeLow;
  std::memcpy(output->name, source.cFileName, sizeof(output->name));
  output->name[sizeof(output->name) - 1] = 0;
  return 0;
}

inline intptr_t _findfirst(const char* pattern, _finddata_t* output) {
  if (!pattern || !output) { errno = EINVAL; return -1; }
  WIN32_FIND_DATAA data{};
  HANDLE handle = FindFirstFileA(pattern, &data);
  if (handle == INVALID_HANDLE_VALUE) return fl_port_crt_find_error();
  if (fl_port_crt_find_data(data, output) != 0) { FindClose(handle); return -1; }
  return reinterpret_cast<intptr_t>(handle);
}

inline int _findnext(intptr_t handle, _finddata_t* output) {
  if (!output) { errno = EINVAL; return -1; }
  WIN32_FIND_DATAA data{};
  if (!FindNextFileA(reinterpret_cast<HANDLE>(handle), &data)) return fl_port_crt_find_error();
  return fl_port_crt_find_data(data, output);
}

inline int _findclose(intptr_t handle) {
  if (!FindClose(reinterpret_cast<HANDLE>(handle))) return fl_port_crt_find_error();
  return 0;
}

#ifndef F_OK
#define F_OK 0
#endif
#ifndef R_OK
#define R_OK 4
#endif
#ifndef W_OK
#define W_OK 2
#endif
#ifndef X_OK
#define X_OK 1
#endif

inline std::string fl_port_io_resolve(const char* path, bool allow_missing_tail) {
  if (!path || !*path) return {};
  const std::string normalized = fl_port::normalize_path_separators(path);
  std::filesystem::path p(normalized);
  auto base = p.is_absolute() ? p.root_path() : std::filesystem::current_path();
  auto rel = p.is_absolute() ? p.relative_path().string() : p.string();
  fl_port::ResolveOptions opts;
  opts.allow_missing_tail = allow_missing_tail;
  if (auto r = fl_port::resolve_path_case_insensitive(base, rel, opts)) return r->string();
  return normalized;
}

inline std::string fl_port_io_resolve_existing(const char* path) {
  return fl_port_io_resolve(path, false);
}

inline int fopen_s(std::FILE** output, const char* path, const char* mode) {
  if (!output) { errno = EINVAL; return EINVAL; }
  *output = nullptr;
  if (!path || !mode) { errno = EINVAL; return EINVAL; }
  const bool creates = mode[0] == 'w' || mode[0] == 'a';
  if (creates) fl_port::clear_path_resolve_cache();
  const std::string resolved = fl_port_io_resolve(path, creates);
  *output = std::fopen(resolved.c_str(), mode);
  if (!*output) return errno;
  if (creates) fl_port::clear_path_resolve_cache();
  return 0;
}

inline int _unlink(const char* path) {
  if (!path) { errno = EINVAL; return -1; }
  const std::string resolved = fl_port_io_resolve_existing(path);
  const int result = ::unlink(resolved.c_str());
  if (!result) fl_port::clear_path_resolve_cache();
  return result;
}

inline int _rmdir(const char* path) {
  if (!path) { errno = EINVAL; return -1; }
  const std::string resolved = fl_port_io_resolve_existing(path);
  const int result = ::rmdir(resolved.c_str());
  if (!result) fl_port::clear_path_resolve_cache();
  return result;
}

inline int _access(const char* path, int mode) {
  if (!path) { errno = ENOENT; return -1; }
  // mode 0 (existence), 2 (write), 4 (read), 6 (read/write) - map to POSIX access checks.
  const std::string resolved = fl_port_io_resolve_existing(path);
  int amode = F_OK;
  if (mode & 4) amode |= R_OK;
  if (mode & 2) amode |= W_OK;
  if (mode & 1) amode |= X_OK;
  if (mode == 0) amode = F_OK;
  return ::access(resolved.c_str(), amode);
}

inline int _mkdir(const char* path) {
  if (!path || !*path) { errno = EINVAL; return -1; }
  const std::string normalized = fl_port::normalize_path_separators(path);
  std::error_code ec;
  // Try to resolve existing parent case-insensitively for engine-created dirs under existing trees.
  std::filesystem::path p(normalized);
  std::filesystem::path target = p;
  if (!p.is_absolute()) {
    auto parent = p.parent_path();
    auto base = std::filesystem::current_path();
    if (!parent.empty()) {
      if (auto rp = fl_port::resolve_path_case_insensitive(base, parent.string(), fl_port::ResolveOptions{false})) {
        target = *rp / p.filename();
      } else {
        target = base / p;
      }
    } else {
      target = base / p;
    }
  }
  if (::mkdir(target.string().c_str(), 0777) == 0) return 0;
  if (errno == EEXIST) {
    ec.clear();
    if (std::filesystem::is_directory(target, ec)) return 0;
  }
  return -1;
}
