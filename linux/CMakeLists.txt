find_package(Threads REQUIRED)
find_package(PkgConfig REQUIRED)
pkg_check_modules(WINPR REQUIRED IMPORTED_TARGET winpr3)
pkg_check_modules(FREETYPE REQUIRED IMPORTED_TARGET freetype2)
pkg_check_modules(FONTCONFIG REQUIRED IMPORTED_TARGET fontconfig)

add_library(fl-linux-platform SHARED
  src/path_util.cpp
  src/platform.cpp
  src/module_loader.cpp
  src/win32_file_shim.cpp
  src/win32_user.cpp
  src/win32_gdi.cpp
  src/xdg_config.cpp
  src/crash.cpp
  src/win32_sync.cpp
  src/win32_memory.cpp
  src/win32_system.cpp
  src/user_paths.cpp
  src/winpr_bridge.cpp)
target_include_directories(fl-linux-platform PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_include_directories(fl-linux-platform SYSTEM PUBLIC "${PROJECT_SOURCE_DIR}/third_party/directx-headers")
target_link_libraries(fl-linux-platform PRIVATE Threads::Threads PkgConfig::WINPR PkgConfig::FREETYPE PkgConfig::FONTCONFIG ${CMAKE_DL_LIBS})
set_target_properties(fl-linux-platform PROPERTIES
  LIBRARY_OUTPUT_DIRECTORY "${FL_BIN_DIR}")

option(FL_BUILD_LINUX_CORE "Build the native i686 core engine modules" OFF)
if(FL_BUILD_LINUX_CORE)
  if(NOT CMAKE_SIZEOF_VOID_P EQUAL 4)
    message(FATAL_ERROR "The native core currently requires i686; use the linux-core preset")
  endif()
  pkg_check_modules(EXPAT REQUIRED IMPORTED_TARGET expat)
  add_library(fl-common-rdl OBJECT
    "${PROJECT_SOURCE_DIR}/src/Common/common_rdlio.cpp"
    "${PROJECT_SOURCE_DIR}/src/Common/common_rdlnodes.cpp"
    "${PROJECT_SOURCE_DIR}/src/Common/common_renderdisplaylist.cpp"
    "${PROJECT_SOURCE_DIR}/src/Common/common_textrender.cpp"
    "${PROJECT_SOURCE_DIR}/src/Common/common_textrender_devicetr.cpp"
    "${PROJECT_SOURCE_DIR}/src/Common/common_string_copy.cpp")
  target_include_directories(fl-common-rdl PUBLIC "${PROJECT_SOURCE_DIR}/src/include")
  target_compile_definitions(fl-common-rdl PRIVATE COMMON_EXPORTS)
  target_compile_options(fl-common-rdl PRIVATE -fms-extensions -fdeclspec)
  target_link_libraries(fl-common-rdl PUBLIC fl-linux-platform PkgConfig::EXPAT)
  function(fl_native_module name)
    add_library(${name} SHARED ${ARGN} src/module_entry.cpp)
    target_include_directories(${name} PRIVATE "${PROJECT_SOURCE_DIR}/src/include")
    target_link_libraries(${name} PRIVATE fl-linux-platform)
    target_compile_definitions(${name} PRIVATE
      DllMain=Fl${name}DllMain FL_NATIVE_DLLMAIN=Fl${name}DllMain)
    target_compile_options(${name} PRIVATE -fms-extensions -fdeclspec)
    target_link_options(${name} PRIVATE -Wl,--no-undefined)
    set_target_properties(${name} PROPERTIES LIBRARY_OUTPUT_DIRECTORY "${FL_BIN_DIR}")
  endfunction()
  fl_native_module(dacom "${PROJECT_SOURCE_DIR}/src/dacom/dacom.cpp")
  target_sources(dacom PRIVATE src/dacom_exports.cpp)
  target_compile_definitions(dacom PRIVATE FL_NATIVE_DACOM)
  fl_native_module(ReadFile "${PROJECT_SOURCE_DIR}/src/ReadFile/ReadFile.cpp"
    "${PROJECT_SOURCE_DIR}/src/ReadFile/DacomStricmp.cpp")
  fl_native_module(x86math "${PROJECT_SOURCE_DIR}/src/x86math/x86math.cpp"
    "${PROJECT_SOURCE_DIR}/src/x86math/dacom_stricmp.cpp")
  fl_native_module(EngBase "${PROJECT_SOURCE_DIR}/src/EngBase/EngBase.cpp"
    "${PROJECT_SOURCE_DIR}/src/EngBase/EngBaseMixer.cpp")
  fl_native_module(system "${PROJECT_SOURCE_DIR}/src/system/system.cpp")
  foreach(name ReadFile x86math EngBase system)
    target_link_libraries(${name} PRIVATE dacom)
  endforeach()
endif()

if(BUILD_TESTING)
  foreach(name m1_platform_tests core_shim_harness abi_module_harness)
    add_executable(${name} tests/${name}.cpp)
    target_link_libraries(${name} PRIVATE fl-linux-platform Threads::Threads)
    add_test(NAME ${name} COMMAND ${name})
  endforeach()
endif()
