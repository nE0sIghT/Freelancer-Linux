include(cmake/PEResources.cmake)

find_package(Threads REQUIRED)
find_package(PkgConfig REQUIRED)
pkg_check_modules(FREETYPE REQUIRED IMPORTED_TARGET freetype2)
pkg_check_modules(FONTCONFIG REQUIRED IMPORTED_TARGET fontconfig)
pkg_check_modules(SDL3 REQUIRED IMPORTED_TARGET GLOBAL sdl3)

add_library(fl-linux-platform SHARED
  src/game_random.cpp
  src/path_util.cpp
  src/platform.cpp
  src/module_loader.cpp
  src/native_com.cpp
  src/native_dp_address.cpp
  src/win32_file_shim.cpp
  src/win32_user.cpp
  src/win32_dialog.cpp
  src/win32_dinput.cpp
  src/win32_resources.cpp
  src/win32_gdi.cpp
  src/xdg_config.cpp
  src/crash.cpp
  src/win32_sync.cpp
  src/win32_memory.cpp
  src/win32_system.cpp
  src/user_paths.cpp
  src/native_primitives.cpp)
target_include_directories(fl-linux-platform PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_include_directories(fl-linux-platform SYSTEM PUBLIC "${PROJECT_SOURCE_DIR}/third_party/directx-headers")
target_link_libraries(fl-linux-platform PRIVATE PkgConfig::SDL3 fl-pe-resources Threads::Threads PkgConfig::FREETYPE PkgConfig::FONTCONFIG ${CMAKE_DL_LIBS})
set_target_properties(fl-linux-platform PROPERTIES
  LIBRARY_OUTPUT_DIRECTORY "${FL_BIN_DIR}")

option(FL_BUILD_LINUX_CORE "Build the native core engine modules" OFF)
option(FL_ALLOW_64BIT_CORE "Attempt core-module compilation on a 64-bit architecture (amd64 bring-up; i686 remains the reference)" OFF)
if(FL_BUILD_LINUX_CORE)
  if(NOT CMAKE_SIZEOF_VOID_P EQUAL 4)
    if(NOT FL_ALLOW_64BIT_CORE)
      message(FATAL_ERROR "The native core currently requires i686; use the linux-core preset (amd64 bring-up: FL_ALLOW_64BIT_CORE=ON)")
    endif()
    message(WARNING "Building core modules for a 64-bit architecture (FL_ALLOW_64BIT_CORE): 32-bit ABI sites must fail loudly, not be emulated; treat failures as inventory, not warnings")
  endif()
  add_library(fl-linux-dpnet STATIC src/native_dp_server.cpp src/native_dp_client.cpp)
  target_include_directories(fl-linux-dpnet PRIVATE include "${PROJECT_SOURCE_DIR}/src/include")
  target_link_libraries(fl-linux-dpnet PRIVATE DPNet)
  set_target_properties(fl-linux-dpnet DPNet PROPERTIES POSITION_INDEPENDENT_CODE ON)
  target_compile_definitions(fl-linux-platform PRIVATE FL_NATIVE_DIRECTPLAY_TRANSPORT)
  target_link_libraries(fl-linux-platform PRIVATE fl-linux-dpnet)
  include(cmake/ResourceData.cmake)
  include(cmake/LicenseData.cmake)
  add_library(fl-native-audio SHARED src/audio_backend.cpp src/audio_mixer.cpp
    src/audio_ring_source.cpp src/sdl_audio_backend.cpp src/audio_directsound.cpp)
  target_link_libraries(fl-native-audio PUBLIC fl-linux-platform PkgConfig::SDL3)
  target_link_options(fl-native-audio PRIVATE -Wl,--no-undefined)
  set_target_properties(fl-native-audio PROPERTIES LIBRARY_OUTPUT_DIRECTORY "${FL_BIN_DIR}")
  add_library(fl-client-audio STATIC src/client_audio.cpp)
  target_link_libraries(fl-client-audio PUBLIC fl-native-audio)
  # Direct ALSA is optional: SDL already supplies the production device backend.
  # Keep file-PCM regression probes available without requiring PulseAudio SDKs.
  pkg_check_modules(ALSA QUIET IMPORTED_TARGET alsa)
  if(ALSA_FOUND)
    add_library(fl-audio-alsa STATIC EXCLUDE_FROM_ALL src/alsa_audio_backend.cpp)
    # NOTE(amd64 audit): the file's #if defined(FL_LINUX_32BIT) guard and the
    # macro's name are 32-bit bring-up labeling only; the implementation is
    # arch-neutral ALSA public-API usage (opaque handles, explicit casts) and
    # is covered by the x64 target and native-audio-data tests.
    target_compile_definitions(fl-audio-alsa PRIVATE FL_LINUX_32BIT=1)
    target_link_libraries(fl-audio-alsa PUBLIC fl-native-audio fl-audio-wav PkgConfig::ALSA)
  endif()
  # One synchronous compressed-audio provider shared by both sound modules.
  pkg_check_modules(MPG123 REQUIRED IMPORTED_TARGET libmpg123)
  add_library(fl-native-acm SHARED src/acm_native.cpp)
  target_include_directories(fl-native-acm PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
  target_compile_definitions(fl-native-acm PUBLIC FL_LINUX_32BIT=1)
  target_compile_options(fl-native-acm PRIVATE -fms-extensions -fdeclspec)
  target_link_libraries(fl-native-acm PRIVATE PkgConfig::MPG123 Threads::Threads)
  target_link_options(fl-native-acm PRIVATE -Wl,--no-undefined)
  set_target_properties(fl-native-acm PROPERTIES LIBRARY_OUTPUT_DIRECTORY "${FL_BIN_DIR}")
  pkg_check_modules(EXPAT REQUIRED IMPORTED_TARGET expat)
  set(FL_FFMPEG_ROOT "" CACHE PATH
    "Optional minimal FFmpeg install prefix; empty uses distribution pkg-config")
  if(FL_FFMPEG_ROOT)
    set(fl_ffmpeg_targets)
    foreach(component avformat avcodec avutil swscale swresample)
      string(TOUPPER "${component}" component_upper)
      find_library(FL_FFMPEG_${component_upper}_LIBRARY NAMES "${component}"
        PATHS "${FL_FFMPEG_ROOT}/lib" NO_DEFAULT_PATH REQUIRED)
      add_library("fl-ffmpeg-${component}" SHARED IMPORTED)
      set_target_properties("fl-ffmpeg-${component}" PROPERTIES
        IMPORTED_LOCATION "${FL_FFMPEG_${component_upper}_LIBRARY}"
        INTERFACE_INCLUDE_DIRECTORIES "${FL_FFMPEG_ROOT}/include")
      list(APPEND fl_ffmpeg_targets "fl-ffmpeg-${component}")
    endforeach()
  else()
    pkg_check_modules(AVFORMAT REQUIRED IMPORTED_TARGET libavformat)
    pkg_check_modules(AVCODEC REQUIRED IMPORTED_TARGET libavcodec)
    pkg_check_modules(AVUTIL REQUIRED IMPORTED_TARGET libavutil)
    pkg_check_modules(SWSCALE REQUIRED IMPORTED_TARGET libswscale)
    pkg_check_modules(SWRESAMPLE REQUIRED IMPORTED_TARGET libswresample)
    set(fl_ffmpeg_targets PkgConfig::AVFORMAT PkgConfig::AVCODEC PkgConfig::AVUTIL
      PkgConfig::SWSCALE PkgConfig::SWRESAMPLE)
  endif()
  add_library(movie SHARED src/movie_backend.cpp)
  target_link_libraries(movie PRIVATE fl-linux-platform PkgConfig::SDL3
    ${fl_ffmpeg_targets})
  target_link_options(movie PRIVATE -Wl,--no-undefined)
  if(FL_FFMPEG_ROOT)
    set_target_properties(movie PROPERTIES
      BUILD_RPATH "${FL_FFMPEG_ROOT}/lib"
      INSTALL_RPATH "\$ORIGIN")
  endif()
  set_target_properties(movie PROPERTIES LIBRARY_OUTPUT_DIRECTORY "${FL_BIN_DIR}")
  add_executable(remux-intro tools/remux_intro.cpp)
  target_link_libraries(remux-intro PRIVATE ${fl_ffmpeg_targets})
  set_target_properties(remux-intro PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${FL_BIN_DIR}")
  add_executable(native-movie-smoke tests/native_movie_smoke.cpp)
  target_include_directories(native-movie-smoke PRIVATE include)
  target_link_libraries(native-movie-smoke PRIVATE movie fl-native-audio PkgConfig::SDL3)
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
  fl_native_module(SoundManager "${PROJECT_SOURCE_DIR}/src/SoundManager/SoundManager.cpp")
  fl_native_module(SoundStreamer "${PROJECT_SOURCE_DIR}/src/SoundStreamer/SoundStreamer.cpp")
  foreach(sound_module SoundManager SoundStreamer)
    target_link_libraries(${sound_module} PRIVATE dacom fl-native-audio fl-native-acm)
  endforeach()
  fl_native_module(ReadFile "${PROJECT_SOURCE_DIR}/src/ReadFile/ReadFile.cpp"
    "${PROJECT_SOURCE_DIR}/src/ReadFile/DacomStricmp.cpp")
  fl_native_module(x86math "${PROJECT_SOURCE_DIR}/src/x86math/x86math.cpp"
    "${PROJECT_SOURCE_DIR}/src/x86math/dacom_stricmp.cpp")
  fl_native_module(EngBase "${PROJECT_SOURCE_DIR}/src/EngBase/EngBase.cpp"
    "${PROJECT_SOURCE_DIR}/src/EngBase/EngBaseMixer.cpp")
  fl_native_module(system "${PROJECT_SOURCE_DIR}/src/system/system.cpp")
  include(cmake/MSBuildSources.cmake)
  fl_msbuild_sources(zlib_sources "${PROJECT_SOURCE_DIR}/src/zlib/zlib.vcxproj")
  add_library(fl-zlib SHARED ${zlib_sources})
  target_include_directories(fl-zlib PUBLIC "${PROJECT_SOURCE_DIR}/src/zlib/vendor"
    PRIVATE "${PROJECT_SOURCE_DIR}/src/zlib/vendor/minizip")
  target_compile_options(fl-zlib PRIVATE -fms-extensions)
  target_compile_definitions(fl-zlib PRIVATE Z_HAVE_UNISTD_H)
  target_link_options(fl-zlib PRIVATE -Wl,--no-undefined)
  set_target_properties(fl-zlib PROPERTIES OUTPUT_NAME zlib LIBRARY_OUTPUT_DIRECTORY "${FL_BIN_DIR}")
  fl_msbuild_sources(dalib_sources "${PROJECT_SOURCE_DIR}/src/DALib/DALib.vcxproj")
  fl_native_module(DALib ${dalib_sources})
  target_compile_definitions(DALib PRIVATE DALIB_EXPORTS)
  target_link_libraries(DALib PRIVATE dacom fl-zlib)
  fl_msbuild_sources(common_sources "${PROJECT_SOURCE_DIR}/src/Common/Common.vcxproj")
  add_library(fl-common-objects OBJECT ${common_sources})
  target_include_directories(fl-common-objects PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include" "${PROJECT_SOURCE_DIR}/src/include" "${PROJECT_SOURCE_DIR}/src/IVP"
    "${PROJECT_SOURCE_DIR}/src/qhull/vendor")
  target_compile_definitions(fl-common-objects PRIVATE COMMON_EXPORTS DllMain=FlCommonDllMain)
  target_compile_options(fl-common-objects PRIVATE -fms-extensions -fdeclspec)
  target_link_libraries(fl-common-objects PRIVATE fl-linux-platform PkgConfig::EXPAT)
  fl_native_module(Common $<TARGET_OBJECTS:fl-common-objects>)
  target_include_directories(Common PUBLIC "${PROJECT_SOURCE_DIR}/src/include")
  target_link_libraries(Common PUBLIC fl-linux-platform PRIVATE dacom DALib qhull PkgConfig::EXPAT)
  target_link_options(Common PRIVATE -Wl,--wrap=rand -Wl,--wrap=srand)
  add_library(ContentAPI SHARED "${PROJECT_SOURCE_DIR}/src/Content/ContentInterface.cpp")
  target_include_directories(ContentAPI PUBLIC "${PROJECT_SOURCE_DIR}/src/include")
  target_compile_options(ContentAPI PRIVATE -fms-extensions -fdeclspec)
  target_link_libraries(ContentAPI PUBLIC fl-linux-platform)
  target_link_options(ContentAPI PRIVATE -Wl,--no-undefined)
  set_target_properties(ContentAPI PROPERTIES LIBRARY_OUTPUT_DIRECTORY "${FL_BIN_DIR}")
  fl_msbuild_sources(server_sources "${PROJECT_SOURCE_DIR}/src/Server/Server.vcxproj")
  fl_native_module(Server ${server_sources})
  target_compile_definitions(Server PRIVATE SERVER_EXPORTS)
  target_include_directories(Server PRIVATE "${PROJECT_SOURCE_DIR}/src/IVP")
  target_link_libraries(Server PRIVATE Common DALib dacom ContentAPI)
  target_link_options(Server PRIVATE -Wl,--wrap=rand -Wl,--wrap=srand)
  fl_msbuild_sources(content_sources "${PROJECT_SOURCE_DIR}/src/Content/Content.vcxproj")
  list(FILTER content_sources EXCLUDE REGEX "/ContentInterface[.]cpp$")
  fl_native_module(Content ${content_sources})
  target_compile_definitions(Content PRIVATE CONTENT_EXPORTS)
  target_include_directories(Content PRIVATE "${PROJECT_SOURCE_DIR}/src/IVP")
  target_link_libraries(Content PRIVATE Common Server DALib dacom ContentAPI)
  target_link_options(Content PRIVATE -Wl,--wrap=rand -Wl,--wrap=srand)
  fl_msbuild_sources(rpclocal_sources "${PROJECT_SOURCE_DIR}/src/rpclocal/rpclocal.vcxproj")
  fl_native_module(rpclocal ${rpclocal_sources})
  target_compile_definitions(rpclocal PRIVATE RPCLOCAL_EXPORTS)
  target_include_directories(rpclocal PRIVATE "${PROJECT_SOURCE_DIR}/src/IVP")
  target_link_libraries(rpclocal PRIVATE Common DALib dacom)
  fl_msbuild_sources(remoteclient_sources "${PROJECT_SOURCE_DIR}/src/RemoteClient/RemoteClient.vcxproj")
  add_library(RemoteClient SHARED EXCLUDE_FROM_ALL ${remoteclient_sources})
  target_include_directories(RemoteClient PRIVATE "${PROJECT_SOURCE_DIR}/src/include")
  target_compile_definitions(RemoteClient PRIVATE FL_SERVER REMOTECLIENT_EXPORTS)
  target_compile_options(RemoteClient PRIVATE -fms-extensions -fdeclspec)
  target_link_libraries(RemoteClient PRIVATE Common DALib dacom Server)
  target_link_options(RemoteClient PRIVATE -Wl,--no-undefined)
  set_target_properties(RemoteClient PROPERTIES LIBRARY_OUTPUT_DIRECTORY "${FL_BIN_DIR}")
  fl_msbuild_sources(remoteserver_sources "${PROJECT_SOURCE_DIR}/src/RemoteServer/RemoteServer.vcxproj")
  add_library(RemoteServer SHARED ${remoteserver_sources})
  target_include_directories(RemoteServer PRIVATE "${PROJECT_SOURCE_DIR}/src/include")
  target_compile_definitions(RemoteServer PRIVATE FL_CLIENT REMOTESERVER_EXPORTS)
  target_compile_options(RemoteServer PRIVATE -fms-extensions -fdeclspec)
  target_link_libraries(RemoteServer PRIVATE Common DALib dacom)
  target_link_options(RemoteServer PRIVATE -Wl,--no-undefined)
  set_target_properties(RemoteServer PROPERTIES LIBRARY_OUTPUT_DIRECTORY "${FL_BIN_DIR}")
  add_executable(flserverd EXCLUDE_FROM_ALL src/dedicated_entry.cpp)
  target_compile_options(flserverd PRIVATE -fms-extensions -fdeclspec)
  target_link_libraries(flserverd PRIVATE RemoteClient Server DALib dacom Common Threads::Threads)
  target_link_options(flserverd PRIVATE -Wl,--no-undefined)
  set_target_properties(flserverd PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${FL_BIN_DIR}")
  add_dependencies(flserverd Content ReadFile x86math EngBase system)
  foreach(name RendComp Shading flmaterials alchemy ximage Deformable2)
    fl_msbuild_sources(component_sources "${PROJECT_SOURCE_DIR}/src/${name}/${name}.vcxproj")
    fl_native_module(${name} ${component_sources})
    target_link_libraries(${name} PRIVATE dacom)
  endforeach()
  target_link_options(Deformable2 PRIVATE -Wl,--wrap=rand -Wl,--wrap=srand)
  pkg_check_modules(SDL3_IMAGE REQUIRED IMPORTED_TARGET GLOBAL sdl3-image)
  add_library(fl-d3dx8 STATIC src/d3dx8_tex.cpp)
  target_include_directories(fl-d3dx8 PRIVATE
    "${PROJECT_SOURCE_DIR}/src/include" "${PROJECT_SOURCE_DIR}/src/TexConvert")
  target_compile_options(fl-d3dx8 PRIVATE -fms-extensions -fdeclspec)
  target_link_libraries(fl-d3dx8 PUBLIC fl-linux-platform PRIVATE TexConvert PkgConfig::SDL3_IMAGE)
  set(FL_DXVK_D3D8_LIBRARY "" CACHE FILEPATH "Native DXVK D3D8 library matching the target architecture")
  fl_msbuild_sources(rp8_sources "${PROJECT_SOURCE_DIR}/src/RP8/RP8.vcxproj")
  if(FL_DXVK_D3D8_LIBRARY)
    if(NOT EXISTS "${FL_DXVK_D3D8_LIBRARY}")
      message(FATAL_ERROR "FL_DXVK_D3D8_LIBRARY does not exist")
    endif()
    get_filename_component(dxvk_directory "${FL_DXVK_D3D8_LIBRARY}" DIRECTORY)
    find_library(dxvk_d3d9_library NAMES dxvk_d3d9
      PATHS "${dxvk_directory}" NO_DEFAULT_PATH NO_CACHE REQUIRED)
    fl_native_module(RP8 ${rp8_sources})
    # Keep both native backend dependencies explicit: installed DXVK D3D8 has
    # no sibling RUNPATH, and ELF RUNPATH does not propagate to indirect deps.
    target_link_libraries(RP8 PRIVATE fl-d3dx8 dacom PkgConfig::SDL3
      "-Wl,--push-state,--no-as-needed"
      "${FL_DXVK_D3D8_LIBRARY}" "${dxvk_d3d9_library}"
      "-Wl,--pop-state")
  endif()
  add_library(fl-rp8-objects OBJECT EXCLUDE_FROM_ALL ${rp8_sources})
  target_include_directories(fl-rp8-objects PRIVATE "${PROJECT_SOURCE_DIR}/src/include")
  target_compile_options(fl-rp8-objects PRIVATE -fms-extensions -fdeclspec)
  target_link_libraries(fl-rp8-objects PRIVATE fl-linux-platform PkgConfig::SDL3)
  # Preserve actual MSBuild source/static-initialization order. The executable
  # below consumes every production client object, without substitute globals.
  fl_msbuild_sources(imeui_sources "${PROJECT_SOURCE_DIR}/src/imeui/imeui.vcxproj")
  list(FILTER imeui_sources EXCLUDE REGEX "/ImeUiCore[.]cpp$")
  fl_native_module(imeui ${imeui_sources} src/imeui_sdl.cpp)
  target_compile_definitions(imeui PRIVATE IMEUI_EXPORTS)
  target_include_directories(imeui PRIVATE "${PROJECT_SOURCE_DIR}/src/imeui")
  target_link_libraries(imeui PRIVATE PkgConfig::SDL3)
  add_dependencies(imeui resource-data-imeui-data)
  fl_msbuild_sources(client_sources "${PROJECT_SOURCE_DIR}/src/freelancer/freelancer.vcxproj")
  add_library(fl-client-objects OBJECT EXCLUDE_FROM_ALL ${client_sources} src/client_gamepad.cpp)
  target_include_directories(fl-client-objects PRIVATE "${PROJECT_SOURCE_DIR}/src/include"
    "${PROJECT_SOURCE_DIR}/src/IVP" "${PROJECT_SOURCE_DIR}/src/freelancer/Client")
  target_compile_definitions(fl-client-objects
    PUBLIC FREELANCER_WIDESCREEN_SUPPORT PRIVATE FREELANCER_EXPORTS FREELANCER_WALK_MODE)
  target_compile_options(fl-client-objects PRIVATE -fms-extensions -fdeclspec)
  target_link_libraries(fl-client-objects PRIVATE fl-linux-platform PkgConfig::SDL3)
  add_executable(freelancer src/client_entry.cpp src/client_startup.cpp)
  pkg_check_modules(GTK3 REQUIRED IMPORTED_TARGET gtk+-3.0)
  add_executable(freelancer-launcher tools/native_launcher.cpp)
  target_include_directories(freelancer-launcher PRIVATE "${PROJECT_SOURCE_DIR}/src/include")
  # Display enumeration for the resolution list (no windows are created; the
  # video subsystem is queried and released before GTK init).
  target_link_libraries(freelancer-launcher PRIVATE PkgConfig::GTK3 PkgConfig::SDL3)
  set_target_properties(freelancer-launcher PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${FL_BIN_DIR}")

  set(FL_SYSTEM_GAME_DATA_ROOT "" CACHE PATH "Optional runtime installation root containing DATA")
  if(FL_SYSTEM_GAME_DATA_ROOT)
    if(NOT IS_ABSOLUTE "${FL_SYSTEM_GAME_DATA_ROOT}")
      message(FATAL_ERROR "FL_SYSTEM_GAME_DATA_ROOT must be an absolute path")
    endif()
    target_compile_definitions(freelancer PRIVATE
      FL_SYSTEM_GAME_DATA_ROOT="${FL_SYSTEM_GAME_DATA_ROOT}")
  endif()
  target_compile_options(freelancer PRIVATE -fms-extensions -fdeclspec)
  target_link_libraries(freelancer PRIVATE fl-client-objects Common DALib dacom imeui
    fl-linux-platform fl-client-license fl-client-audio PkgConfig::SDL3)
  target_link_options(freelancer PRIVATE -Wl,--no-undefined -Wl,--wrap=rand -Wl,--wrap=srand)
  set_target_properties(freelancer PROPERTIES ENABLE_EXPORTS ON
    RUNTIME_OUTPUT_DIRECTORY "${FL_BIN_DIR}")
  add_dependencies(freelancer fl-resource-data RemoteServer)
  # Stage only our source-controlled runtime configuration/data. No retail
  # executable components or game DATA are copied into the build tree.
  set(fl_runtime_config)
  foreach(runtime_file DACOM.INI dacomsrv.ini freelancer.ini flconfigdatabase.txt)
    set(config_source "${PROJECT_SOURCE_DIR}/bin/${runtime_file}")
    configure_file("${config_source}" "${FL_BIN_DIR}/${runtime_file}" COPYONLY)
    list(APPEND fl_runtime_config "${config_source}")
  endforeach()
  # The two recovered Lua 3.2 runtimes have separate globals and implementations.
  # Hide their C symbols so ELF cannot interpose one VM into the other module.
  foreach(name luaprofile Thorn)
    fl_msbuild_sources(script_sources "${PROJECT_SOURCE_DIR}/src/${name}/${name}.vcxproj")
    set(vm_sources ${script_sources})
    list(FILTER vm_sources INCLUDE REGEX "[.]c$")
    list(FILTER script_sources EXCLUDE REGEX "[.]c$")
    add_library(fl-${name}-vm OBJECT ${vm_sources})
    target_include_directories(fl-${name}-vm PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include" "${PROJECT_SOURCE_DIR}/src/include"
      "${PROJECT_SOURCE_DIR}/src/${name}/lua32/include" "${PROJECT_SOURCE_DIR}/src/${name}/lua32/src")
    target_compile_options(fl-${name}-vm PRIVATE -fvisibility=hidden -fms-extensions)
    fl_native_module(${name} ${script_sources} $<TARGET_OBJECTS:fl-${name}-vm>)
    target_include_directories(${name} PRIVATE
      "${PROJECT_SOURCE_DIR}/src/${name}/lua32/include" "${PROJECT_SOURCE_DIR}/src/${name}/lua32/src")
    target_link_libraries(${name} PRIVATE dacom)
  endforeach()
  target_link_options(Thorn PRIVATE -Wl,--wrap=rand -Wl,--wrap=srand)
  add_executable(native-world-data tools/world_data_probe.cpp)
  target_compile_options(native-world-data PRIVATE -fms-extensions -fdeclspec)
  target_link_libraries(native-world-data PRIVATE Common DALib dacom)
  add_dependencies(native-world-data ReadFile x86math EngBase system)
  foreach(name ReadFile x86math EngBase system)
    target_link_libraries(${name} PRIVATE dacom)
  endforeach()

  # RP8 requires the configured native DXVK backend. The AppImage component
  # installs project output and runtime data explicitly, including DACOM modules.
  if(TARGET RP8)
    set(fl_appimage_targets
      freelancer freelancer-launcher import-game-resources remux-intro
      fl-linux-platform fl-native-audio fl-native-acm movie ContentAPI fl-zlib
      dacom DALib Common Server Content rpclocal RemoteServer
      SoundManager SoundStreamer ReadFile x86math EngBase system
      RendComp Shading flmaterials alchemy ximage Deformable2
      imeui luaprofile Thorn RP8)
    add_custom_target(appimage-payload DEPENDS ${fl_appimage_targets})
    set_target_properties(${fl_appimage_targets} PROPERTIES INSTALL_RPATH "\$ORIGIN")
    install(TARGETS ${fl_appimage_targets}
      RUNTIME DESTINATION bin COMPONENT appimage EXCLUDE_FROM_ALL
      LIBRARY DESTINATION bin COMPONENT appimage EXCLUDE_FROM_ALL)
    # The IME settings are read from a project-built resource-only container.
    install(FILES ${fl_runtime_config} "${FL_BIN_DIR}/imeui-data.dll"
      DESTINATION bin COMPONENT appimage EXCLUDE_FROM_ALL)
    install(FILES
      tools/install_game_data.py tools/install_hd_pack.py
      tools/install_hd_shaders.py tools/hd_shader_files.json tools/frc2flres.py
      tools/prepare_game_resources.py tools/generate_eula_text.py
      DESTINATION tools COMPONENT appimage EXCLUDE_FROM_ALL)
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tools/hd_packs.json")
      install(FILES tools/hd_packs.json tools/hd_packs.ini
        DESTINATION tools COMPONENT appimage EXCLUDE_FROM_ALL)
    endif()
    install(FILES "${PROJECT_SOURCE_DIR}/LICENSE"
      DESTINATION licenses/project COMPONENT appimage EXCLUDE_FROM_ALL)
    foreach(dependency dr_libs pe-bliss2 native-linux flsharp flplusplus)
      install(FILES "${PROJECT_SOURCE_DIR}/third_party/${dependency}/LICENSE"
        DESTINATION "licenses/${dependency}" COMPONENT appimage EXCLUDE_FROM_ALL)
    endforeach()
    install(FILES
      "${PROJECT_SOURCE_DIR}/third_party/directx-headers/COPYING.MinGW-w64.txt"
      "${PROJECT_SOURCE_DIR}/third_party/directx-headers/COPYING.LGPLv2.1"
      DESTINATION licenses/directx-headers COMPONENT appimage EXCLUDE_FROM_ALL)
    set(extra_data "${PROJECT_SOURCE_DIR}/DATA_EXTRA")
    install(FILES
      "${extra_data}/SHADERS/common.hlsli"
      "${extra_data}/SHADERS/debug_depth.hlsl"
      "${extra_data}/SHADERS/nebula_composite.hlsl"
      "${extra_data}/SHADERS/nebula_volume.hlsl"
      "${extra_data}/SHADERS/nebula_volume.hlsli"
      DESTINATION DATA_EXTRA/SHADERS COMPONENT appimage EXCLUDE_FROM_ALL)
    install(FILES "${extra_data}/VOLUMETRIC/volumetric.ini"
      DESTINATION DATA_EXTRA/VOLUMETRIC COMPONENT appimage EXCLUDE_FROM_ALL)
  endif()
endif()

if(BUILD_TESTING)
  foreach(name m1_platform_tests core_shim_harness abi_module_harness)
    add_executable(${name} tests/${name}.cpp)
    target_link_libraries(${name} PRIVATE fl-linux-platform Threads::Threads)
    add_test(NAME ${name} COMMAND ${name})
  endforeach()
endif()
