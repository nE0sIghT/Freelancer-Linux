# 64-bit (x86_64) Linux toolchain for Freelancer native port bring-up.
# Usage:
#   cmake -S linux -B linux/build-x64 --toolchain linux/cmake/toolchain-linux-x86_64.cmake
#
# Provides a dedicated toolchain file (mirroring the i686 bring-up toolchain)
# so configure-time dependency checks run with explicit, consistent flags.

set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR x86_64)

# Prefer clang/gcc; callers may override compilers.
if(NOT DEFINED CMAKE_C_COMPILER)
  find_program(CMAKE_C_COMPILER NAMES clang gcc)
endif()
if(NOT DEFINED CMAKE_CXX_COMPILER)
  find_program(CMAKE_CXX_COMPILER NAMES clang++ g++)
endif()

# Native x86_64 build flags (no -m32). SSE2 is baseline on x86_64.
set(CMAKE_C_FLAGS_INIT "")
set(CMAKE_CXX_FLAGS_INIT "")
set(CMAKE_EXE_LINKER_FLAGS_INIT "")
set(CMAKE_SHARED_LINKER_FLAGS_INIT "")
set(CMAKE_MODULE_LINKER_FLAGS_INIT "")

# Improve diagnostics for portability/ABI issues early.
set(FL_LINUX_PORT_WARNING_FLAGS "-Wall -Wextra -Wconversion -Wno-unused-parameter" CACHE STRING "Default warning flags for Linux port targets")

# Resolve native x86_64 dev packages rather than the i686 multilib ones an
# ambient PKG_CONFIG_LIBDIR (e.g. the i686 port environment) may point at.
set(FL_PKG_CONFIG_LIBDIR "" CACHE STRING "Override pkg-config search dirs for the x86_64 target")
# Compiler and dependency probes re-enter this file in their own CMake projects.
list(APPEND CMAKE_TRY_COMPILE_PLATFORM_VARIABLES FL_PKG_CONFIG_LIBDIR)
if(FL_PKG_CONFIG_LIBDIR)
  set(ENV{PKG_CONFIG_LIBDIR} "${FL_PKG_CONFIG_LIBDIR}")
else()
  if(NOT DEFINED CMAKE_C_COMPILER)
    find_program(CMAKE_C_COMPILER NAMES clang gcc)
  endif()
  set(FL_NATIVE_MULTIARCH "")
  if(CMAKE_C_COMPILER)
    execute_process(COMMAND "${CMAKE_C_COMPILER}" -print-multiarch
      OUTPUT_VARIABLE FL_NATIVE_MULTIARCH
      ERROR_QUIET OUTPUT_STRIP_TRAILING_WHITESPACE)
  endif()
  if(FL_NATIVE_MULTIARCH AND EXISTS "/usr/lib/${FL_NATIVE_MULTIARCH}/pkgconfig")
    set(ENV{PKG_CONFIG_LIBDIR} "/usr/lib/${FL_NATIVE_MULTIARCH}/pkgconfig:/usr/share/pkgconfig")
  elseif(EXISTS "/usr/lib/x86_64-linux-gnu/pkgconfig")
    set(ENV{PKG_CONFIG_LIBDIR} "/usr/lib/x86_64-linux-gnu/pkgconfig:/usr/share/pkgconfig")
  elseif(EXISTS "/usr/lib64/pkgconfig")
    set(ENV{PKG_CONFIG_LIBDIR} "/usr/lib64/pkgconfig")
  endif()
endif()
