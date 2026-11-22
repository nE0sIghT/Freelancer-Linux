find_package(Threads REQUIRED)
find_package(PkgConfig REQUIRED)
pkg_check_modules(WINPR REQUIRED IMPORTED_TARGET winpr3)

add_library(fl-linux-platform SHARED
  src/path_util.cpp
  src/platform.cpp
  src/module_loader.cpp
  src/win32_file_shim.cpp
  src/win32_user.cpp
  src/xdg_config.cpp
  src/crash.cpp
  src/win32_sync.cpp
  src/win32_memory.cpp
  src/winpr_bridge.cpp)
target_include_directories(fl-linux-platform PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(fl-linux-platform PRIVATE Threads::Threads PkgConfig::WINPR ${CMAKE_DL_LIBS})
set_target_properties(fl-linux-platform PROPERTIES
  LIBRARY_OUTPUT_DIRECTORY "${FL_BIN_DIR}")

if(BUILD_TESTING)
  foreach(name m1_platform_tests core_shim_harness abi_module_harness)
    add_executable(${name} tests/${name}.cpp)
    target_link_libraries(${name} PRIVATE fl-linux-platform Threads::Threads)
    add_test(NAME ${name} COMMAND ${name})
  endforeach()
endif()
