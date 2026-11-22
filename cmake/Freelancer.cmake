# Shared target helpers adapted from Cellcote PR #95.
# Windows remains on MSBuild; Linux core targets are introduced incrementally.

include_guard(GLOBAL)

set(FL_SRC_DIR "${PROJECT_SOURCE_DIR}/src")

if(MSVC AND NOT CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
  set(FL_WINDOWS TRUE)
else()
  set(FL_WINDOWS FALSE)
endif()

# ---------------------------------------------------------------------------------------------
# Portable build (GCC / Clang): plain CMake targets for the PORTABLE modules.
# ---------------------------------------------------------------------------------------------
if(NOT FL_WINDOWS)
  if(WIN32)
    message(FATAL_ERROR "On Windows, Freelancer builds with MSVC (cl.exe) only; use the presets "
                        "in CMakePresets.json from a Developer Command Prompt.")
  endif()
  set(FL_PLATFORM "${CMAKE_SYSTEM_NAME}")
  if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Release or Debug" FORCE)
  endif()
  set(CMAKE_CXX_STANDARD 17)
  set(CMAKE_CXX_STANDARD_REQUIRED ON)
  set(CMAKE_CXX_EXTENSIONS OFF)
  set(FL_BIN_DIR "${CMAKE_BINARY_DIR}/bin")
  option(FL_SANITIZE "AddressSanitizer and UndefinedBehaviorSanitizer for the portable modules" OFF)
  if(FL_SANITIZE)
    # No recovery: undefined behaviour stops the test with a failure instead of a warning.
    add_compile_options(-fsanitize=address,undefined -fno-sanitize-recover=all
                        -fno-omit-frame-pointer)
    add_link_options(-fsanitize=address,undefined)
    if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
      # Shared modules retain --no-undefined: resolve instrumentation against the
      # same shared runtime used by the executable, rather than hiding all errors.
      add_link_options(-shared-libsan)
      if(CMAKE_SIZEOF_VOID_P EQUAL 4)
        set(_fl_sanitizer_arch i386)
      else()
        set(_fl_sanitizer_arch "${CMAKE_SYSTEM_PROCESSOR}")
      endif()
      execute_process(COMMAND "${CMAKE_CXX_COMPILER}" ${CMAKE_CXX_COMPILER_ARG1}
        "-print-file-name=libclang_rt.asan-${_fl_sanitizer_arch}.so"
        OUTPUT_VARIABLE _fl_sanitizer_lib OUTPUT_STRIP_TRAILING_WHITESPACE
        COMMAND_ERROR_IS_FATAL ANY)
      if(NOT EXISTS "${_fl_sanitizer_lib}")
        message(FATAL_ERROR "Missing Clang shared ASan runtime: ${_fl_sanitizer_lib}")
      endif()
      get_filename_component(_fl_sanitizer_dir "${_fl_sanitizer_lib}" DIRECTORY)
      add_link_options("-Wl,-rpath,${_fl_sanitizer_dir}")
    endif()
  endif()

  # fl_add_module(<name> <DLL|EXE|LIB> <RETAIL|PORT|TOOL> PORTABLE ... SOURCES <files...>)
  # The Windows-only arguments (.rc and .def files, linker and character-set flags) are accepted
  # and ignored, so that a module's CMakeLists.txt has one form for every platform.
  function(fl_add_module name kind)
    cmake_parse_arguments(PARSE_ARGV 2 A
      "RETAIL;PORT;TOOL;PORTABLE;NO_WPO;UNICODE;MFC;CONSOLE;NO_SAFESEH;NO_INCREMENTAL;EXPORTS"
      "OUTPUT_NAME;WARNING_LEVEL;DEF" "SOURCES;ITEM_DEFAULTS")
    if(NOT A_PORTABLE)
      message(FATAL_ERROR "fl_add_module(${name}): not PORTABLE, so Windows-only; leave it out "
                          "of FL_PORTABLE_PROJECTS (CMakeLists.txt).")
    endif()
    set(_sources ${A_SOURCES})
    list(FILTER _sources EXCLUDE REGEX "\\.(rc|def)$")
    if(kind STREQUAL "EXE")
      add_executable(${name} ${_sources})
    elseif(kind STREQUAL "DLL")
      add_library(${name} SHARED ${_sources})
    elseif(kind STREQUAL "LIB")
      add_library(${name} STATIC ${_sources})
    else()
      message(FATAL_ERROR "fl_add_module(${name}): unknown kind ${kind}")
    endif()
    if(A_OUTPUT_NAME)
      set_property(TARGET ${name} PROPERTY OUTPUT_NAME "${A_OUTPUT_NAME}")
    endif()
    set_target_properties(${name} PROPERTIES
      RUNTIME_OUTPUT_DIRECTORY "${FL_BIN_DIR}"
      LIBRARY_OUTPUT_DIRECTORY "${FL_BIN_DIR}"
      ARCHIVE_OUTPUT_DIRECTORY "${FL_BIN_DIR}")
    target_include_directories(${name} PRIVATE "${FL_SRC_DIR}/include" "${FL_SRC_DIR}/IVP")
    target_compile_definitions(${name} PRIVATE FREELANCER_ENABLE_TICK_PROFILE=0)
    target_compile_options(${name} PRIVATE
      $<$<COMPILE_LANGUAGE:CXX>:-Wall -Wextra>)
  endfunction()

  function(fl_includes name)
    cmake_parse_arguments(PARSE_ARGV 1 A "AFTER_COMMON" "" "")
    target_include_directories(${name} PRIVATE ${A_UNPARSED_ARGUMENTS})
  endfunction()
  function(fl_defines name)
    target_compile_definitions(${name} PRIVATE ${ARGN})
  endfunction()
  function(fl_link name)
    cmake_parse_arguments(PARSE_ARGV 1 A "" "" "LIBS;REFERENCES;LIBDIRS")
    if(A_REFERENCES)
      target_link_libraries(${name} PRIVATE ${A_REFERENCES})
    endif()
  endfunction()
  # MSVC-only settings: nothing to do here.
  foreach(_fn fl_item fl_cl_options fl_rc fl_order_after fl_copy_dev_ini fl_copy_asan_runtime)
    cmake_language(EVAL CODE "function(${_fn})\nendfunction()")
  endforeach()
  return()
endif()
