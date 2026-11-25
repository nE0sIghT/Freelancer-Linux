# Linux build foundation; the Windows reference remains src/Freelancer.sln.
cmake_minimum_required(VERSION 3.27)
project(FreelancerDecomp LANGUAGES C CXX)

if(WIN32)
  message(FATAL_ERROR "Use src/Freelancer.sln with MSBuild for the Windows reference build.")
endif()

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

# Keep optimized native builds useful for crash reports and stack unwinding.
option(FL_NATIVE_DEBUG_INFO "Keep native debug symbols and frame pointers" ON)
if(FL_NATIVE_DEBUG_INFO AND CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  add_compile_options(-g -fno-omit-frame-pointer)
  if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    add_link_options(-Wl,--build-id=sha1)
  endif()
endif()

list(APPEND CMAKE_MODULE_PATH "${PROJECT_SOURCE_DIR}/cmake")
include(Freelancer)
include(CTest)

find_package(Python3 COMPONENTS Interpreter REQUIRED)

add_subdirectory(src/qhull)
add_subdirectory(src/TexConvert)
add_subdirectory(src/DPNet)
# The PCM WAV decoder has no window, device or platform-runtime dependency.
add_library(fl-audio-wav STATIC linux/src/audio_wav.cpp)
target_include_directories(fl-audio-wav PUBLIC "${PROJECT_SOURCE_DIR}/linux/include")
option(FL_BUILD_LINUX_PLATFORM "Build the Linux platform shim and its tests" OFF)
if(FL_BUILD_LINUX_PLATFORM)
  add_subdirectory(linux)
endif()
if(BUILD_TESTING)
  add_subdirectory(tests)
endif()

add_custom_target(dependency-graph
  COMMAND "${Python3_EXECUTABLE}" linux/tools/generate_vcxproj_dep_graph.py
    --src src --json-out "${CMAKE_BINARY_DIR}/vcxproj-dependencies.json"
    --md-out "${CMAKE_BINARY_DIR}/vcxproj-dependencies.md"
  WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}"
  COMMENT "Extract MSBuild references and library dependencies")
