add_executable(portable-numerics portable_numerics.cpp)
target_include_directories(portable-numerics PRIVATE "${PROJECT_SOURCE_DIR}/src")
target_compile_options(portable-numerics PRIVATE -frounding-math -ffp-contract=off)
target_link_libraries(portable-numerics PRIVATE m)
add_test(NAME portable-numerics COMMAND portable-numerics)

add_executable(portable-lua-numbers portable_lua_numbers.c)
target_include_directories(portable-lua-numbers PRIVATE "${PROJECT_SOURCE_DIR}/src/include")
target_compile_options(portable-lua-numbers PRIVATE -frounding-math -ffp-contract=off)
target_link_libraries(portable-lua-numbers PRIVATE m)
add_test(NAME portable-lua-numbers COMMAND portable-lua-numbers)

add_executable(portable-utf16-login portable_utf16_login.cpp)
target_include_directories(portable-utf16-login PRIVATE "${PROJECT_SOURCE_DIR}/src/include")
add_test(NAME portable-utf16-login COMMAND portable-utf16-login)

add_executable(native-ui-page-desc native_ui_page_desc.cpp
  "${PROJECT_SOURCE_DIR}/src/freelancer/Client/ui_page_desc.cpp")
target_include_directories(native-ui-page-desc PRIVATE
  "${PROJECT_SOURCE_DIR}/src/freelancer/Client")
add_test(NAME native-ui-page-desc COMMAND native-ui-page-desc)
set_tests_properties(native-ui-page-desc PROPERTIES TIMEOUT 15)

add_executable(audio-wav "${PROJECT_SOURCE_DIR}/linux/tests/audio_wav_tests.cpp")
target_link_libraries(audio-wav PRIVATE fl-audio-wav)
add_test(NAME audio-wav COMMAND audio-wav)

if(TARGET fl-native-acm)
  find_program(LAME_EXECUTABLE NAMES lame REQUIRED)
  add_executable(native-acm-formats native_acm_formats.cpp)
  target_link_libraries(native-acm-formats PRIVATE fl-native-acm)
  target_compile_options(native-acm-formats PRIVATE -fms-extensions -fdeclspec)
  foreach(mode alignment constraints)
    add_test(NAME native-acm-${mode} COMMAND native-acm-formats ${mode})
  endforeach()
  set(acm_fixture "${CMAKE_CURRENT_BINARY_DIR}/native-acm-synthetic.mp3")
  add_custom_command(OUTPUT "${acm_fixture}"
    BYPRODUCTS "${CMAKE_CURRENT_BINARY_DIR}/native-acm-synthetic.wav"
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/generate_acm_fixture.py"
      "${LAME_EXECUTABLE}" "${acm_fixture}"
    DEPENDS generate_acm_fixture.py VERBATIM)
  add_custom_target(native-acm-fixture DEPENDS "${acm_fixture}")
  add_executable(native-acm-streaming native_acm_streaming.cpp)
  target_link_libraries(native-acm-streaming PRIVATE fl-native-acm)
  target_compile_options(native-acm-streaming PRIVATE -fms-extensions -fdeclspec)
  add_dependencies(native-acm-streaming native-acm-fixture)
  add_executable(native-acm-reset native_acm_reset.cpp)
  target_link_libraries(native-acm-reset PRIVATE fl-native-acm)
  target_compile_options(native-acm-reset PRIVATE -fms-extensions -fdeclspec)
  add_dependencies(native-acm-reset native-acm-fixture)
  add_test(NAME native-acm-reset COMMAND native-acm-reset "${acm_fixture}")
  set_tests_properties(native-acm-reset PROPERTIES TIMEOUT 20)
  set(acm_stereo_fixture "${CMAKE_CURRENT_BINARY_DIR}/native-acm-stereo.mp3")
  add_custom_command(OUTPUT "${acm_stereo_fixture}"
    BYPRODUCTS "${CMAKE_CURRENT_BINARY_DIR}/native-acm-stereo.wav"
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/generate_acm_fixture.py"
      "${LAME_EXECUTABLE}" "${acm_stereo_fixture}" stereo
    DEPENDS generate_acm_fixture.py VERBATIM)
  add_custom_target(native-acm-stereo-fixture DEPENDS "${acm_stereo_fixture}")
  add_executable(native-acm-stereo native_acm_stereo.cpp)
  target_link_libraries(native-acm-stereo PRIVATE fl-native-acm)
  target_compile_options(native-acm-stereo PRIVATE -fms-extensions -fdeclspec)
  add_dependencies(native-acm-stereo native-acm-stereo-fixture)
  foreach(mode stereo mismatch size)
    add_test(NAME native-acm-${mode} COMMAND native-acm-stereo "${acm_stereo_fixture}" ${mode})
    set_tests_properties(native-acm-${mode} PROPERTIES TIMEOUT 20)
  endforeach()
  foreach(mode chunks drain)
    add_test(NAME native-acm-${mode} COMMAND native-acm-streaming "${acm_fixture}" ${mode})
    set_tests_properties(native-acm-${mode} PROPERTIES TIMEOUT 20)
  endforeach()
endif()

if(TARGET fl-client-objects AND TARGET rpclocal)
  add_executable(native-headless-sp-probe EXCLUDE_FROM_ALL native_headless_sp_probe.cpp
    "${PROJECT_SOURCE_DIR}/linux/src/client_startup.cpp")
  target_include_directories(native-headless-sp-probe PRIVATE "${PROJECT_SOURCE_DIR}/src/include"
    "${PROJECT_SOURCE_DIR}/src/freelancer/Client")
  target_compile_options(native-headless-sp-probe PRIVATE -fms-extensions -fdeclspec)
  target_link_libraries(native-headless-sp-probe PRIVATE fl-client-objects Common DALib dacom imeui
    fl-linux-platform fl-client-license fl-client-audio PkgConfig::SDL3)
  target_link_options(native-headless-sp-probe PRIVATE -Wl,--no-undefined)
  set_target_properties(native-headless-sp-probe PROPERTIES ENABLE_EXPORTS ON)
  add_dependencies(native-headless-sp-probe rpclocal Server Content ReadFile x86math EngBase system
    fl-resource-data)

  add_executable(native-client-module-identity native_client_module_identity.cpp
    "${PROJECT_SOURCE_DIR}/linux/src/client_startup.cpp")
  target_include_directories(native-client-module-identity PRIVATE "${PROJECT_SOURCE_DIR}/src/include"
    "${PROJECT_SOURCE_DIR}/src/freelancer/Client")
  target_compile_options(native-client-module-identity PRIVATE -fms-extensions -fdeclspec)
  target_link_libraries(native-client-module-identity PRIVATE fl-client-objects Common DALib dacom imeui
    fl-linux-platform fl-client-license fl-client-audio PkgConfig::SDL3)
  target_link_options(native-client-module-identity PRIVATE -Wl,--no-undefined)
  set_target_properties(native-client-module-identity PROPERTIES ENABLE_EXPORTS ON)
  add_dependencies(native-client-module-identity rpclocal)
  foreach(mode main main-load module)
    add_test(NAME native-client-module-${mode} COMMAND native-client-module-identity "${FL_BIN_DIR}" ${mode})
    set_tests_properties(native-client-module-${mode} PROPERTIES TIMEOUT 15)
  endforeach()
endif()

if(TARGET SoundManager AND TARGET SoundStreamer)
  add_executable(native-client-audio native_client_audio.cpp)
  target_include_directories(native-client-audio PRIVATE "${PROJECT_SOURCE_DIR}/src/include")
  target_link_libraries(native-client-audio PRIVATE dacom fl-client-audio)
  target_compile_options(native-client-audio PRIVATE -fms-extensions -fdeclspec)
  add_dependencies(native-client-audio SoundManager SoundStreamer ReadFile)
  foreach(mode explicit atexit failure)
    add_test(NAME native-client-audio-${mode} COMMAND native-client-audio "${FL_BIN_DIR}" ${mode})
    if(mode STREQUAL "failure")
      set(audio_driver "native-test-unavailable-driver")
    else()
      set(audio_driver "disk")
    endif()
    set_tests_properties(native-client-audio-${mode} PROPERTIES TIMEOUT 15 ENVIRONMENT
      "SDL_VIDEODRIVER=dummy;SDL_AUDIODRIVER=${audio_driver};SDL_AUDIO_DISK_OUTPUT_FILE=${CMAKE_CURRENT_BINARY_DIR}/client-audio-${mode}.raw")
  endforeach()
  foreach(contract dual shared)
    add_executable(native-sound-${contract} native_sound_${contract}.cpp)
    target_include_directories(native-sound-${contract} PRIVATE "${PROJECT_SOURCE_DIR}/src/include")
    target_link_libraries(native-sound-${contract} PRIVATE dacom fl-linux-platform)
    target_compile_options(native-sound-${contract} PRIVATE -fms-extensions -fdeclspec)
    if(contract STREQUAL "shared")
      target_link_libraries(native-sound-${contract} PRIVATE fl-native-audio)
    endif()
    add_dependencies(native-sound-${contract} SoundManager SoundStreamer)
    foreach(order manager-first streamer-first)
      foreach(scope local global)
        set(scope_argument "")
        if(scope STREQUAL "global")
          set(scope_argument --global)
        endif()
        add_test(NAME native-sound-${contract}-${order}-${scope}
          COMMAND native-sound-${contract} "${FL_BIN_DIR}" ${order} ${scope_argument})
        set_tests_properties(native-sound-${contract}-${order}-${scope} PROPERTIES TIMEOUT 20)
      endforeach()
    endforeach()
  endforeach()
  add_executable(native-sound-consumers native_sound_consumers.cpp)
  target_include_directories(native-sound-consumers PRIVATE "${PROJECT_SOURCE_DIR}/src/include")
  target_link_libraries(native-sound-consumers PRIVATE dacom fl-linux-platform fl-native-audio)
  target_compile_options(native-sound-consumers PRIVATE -fms-extensions -fdeclspec)
  add_dependencies(native-sound-consumers SoundManager SoundStreamer ReadFile)
  add_executable(native-sound-mp3-riff native_sound_mp3_riff.cpp)
  target_include_directories(native-sound-mp3-riff PRIVATE "${PROJECT_SOURCE_DIR}/src/include")
  target_link_libraries(native-sound-mp3-riff PRIVATE dacom fl-linux-platform fl-native-audio)
  target_compile_options(native-sound-mp3-riff PRIVATE -fms-extensions -fdeclspec)
  add_dependencies(native-sound-mp3-riff SoundManager ReadFile native-acm-fixture native-acm-stereo-fixture)
  add_test(NAME native-sound-mp3-riff COMMAND native-sound-mp3-riff "${FL_BIN_DIR}"
    "${CMAKE_CURRENT_BINARY_DIR}/mp3-riff-fixtures" "${acm_fixture}" "${acm_stereo_fixture}")
  set_tests_properties(native-sound-mp3-riff PROPERTIES TIMEOUT 20 ENVIRONMENT
    "SDL_VIDEODRIVER=dummy;SDL_AUDIODRIVER=disk;SDL_AUDIO_DISK_OUTPUT_FILE=${CMAKE_CURRENT_BINARY_DIR}/sound-mp3-riff.raw")
  add_executable(native-sound-riff native_sound_riff.cpp)
  target_include_directories(native-sound-riff PRIVATE "${PROJECT_SOURCE_DIR}/src/include")
  target_link_libraries(native-sound-riff PRIVATE dacom fl-linux-platform fl-native-audio)
  target_compile_options(native-sound-riff PRIVATE -fms-extensions -fdeclspec)
  add_dependencies(native-sound-riff SoundManager ReadFile)
  add_test(NAME native-sound-riff COMMAND native-sound-riff "${FL_BIN_DIR}"
    "${CMAKE_CURRENT_BINARY_DIR}/sound-riff-fixtures")
  set_tests_properties(native-sound-riff PROPERTIES TIMEOUT 15 ENVIRONMENT
    "SDL_VIDEODRIVER=dummy;SDL_AUDIODRIVER=disk;SDL_AUDIO_DISK_OUTPUT_FILE=${CMAKE_CURRENT_BINARY_DIR}/sound-riff.raw")
  add_test(NAME native-sound-consumers COMMAND native-sound-consumers "${FL_BIN_DIR}")
  set_tests_properties(native-sound-consumers PROPERTIES TIMEOUT 15 ENVIRONMENT
    "SDL_VIDEODRIVER=dummy;SDL_AUDIODRIVER=disk;SDL_AUDIO_DISK_OUTPUT_FILE=${CMAKE_CURRENT_BINARY_DIR}/sound-consumers.raw")
  add_test(NAME native-sound-consumers-own-device
    COMMAND native-sound-consumers "${FL_BIN_DIR}" --own-device)
  set_tests_properties(native-sound-consumers-own-device PROPERTIES TIMEOUT 15 ENVIRONMENT
    "SDL_VIDEODRIVER=dummy;SDL_AUDIODRIVER=disk;SDL_AUDIO_DISK_OUTPUT_FILE=${CMAKE_CURRENT_BINARY_DIR}/sound-consumers-own-device.raw")
endif()

if(TARGET fl-linux-platform)
  add_executable(native-primitives-lifetime native_primitives_lifetime.cpp)
  target_link_libraries(native-primitives-lifetime PRIVATE fl-linux-platform Threads::Threads)
  add_test(NAME native-primitives-lifetime COMMAND native-primitives-lifetime)
  add_test(NAME native-primitives-abandonment COMMAND native-primitives-lifetime abandonment)
  set_tests_properties(native-primitives-lifetime native-primitives-abandonment PROPERTIES TIMEOUT 10)
  add_executable(native-thread-completion native_thread_completion.cpp)
  target_link_libraries(native-thread-completion PRIVATE fl-linux-platform Threads::Threads)
  add_test(NAME native-thread-completion COMMAND native-thread-completion)
  set_tests_properties(native-thread-completion PROPERTIES TIMEOUT 5)
  add_executable(native-thread-cleanup-event native_thread_cleanup_event.cpp)
  target_link_libraries(native-thread-cleanup-event PRIVATE fl-linux-platform Threads::Threads)
  add_test(NAME native-thread-cleanup-event COMMAND native-thread-cleanup-event)
  set_tests_properties(native-thread-cleanup-event PROPERTIES TIMEOUT 5)
  add_executable(native-thread-cleanup-mutex native_thread_cleanup_mutex.cpp)
  target_link_libraries(native-thread-cleanup-mutex PRIVATE fl-linux-platform Threads::Threads)
  add_test(NAME native-thread-cleanup-mutex COMMAND native-thread-cleanup-mutex)
  set_tests_properties(native-thread-cleanup-mutex PROPERTIES TIMEOUT 5)
endif()

if(TARGET fl-native-audio)
  add_executable(native-audio-mixer "${PROJECT_SOURCE_DIR}/linux/tests/audio_mixer_tests.cpp")
  target_link_libraries(native-audio-mixer PRIVATE fl-native-audio)
  add_test(NAME native-audio-mixer COMMAND native-audio-mixer)
  add_executable(native-audio-ring native_audio_ring.cpp)
  target_link_libraries(native-audio-ring PRIVATE fl-native-audio)
  foreach(mode decode alignment oversize)
    add_test(NAME native-audio-ring-${mode} COMMAND native-audio-ring ${mode})
  endforeach()
  add_executable(native-audio-sdl native_audio_sdl.cpp)
  target_link_libraries(native-audio-sdl PRIVATE fl-native-audio)
  foreach(channels mono stereo directsound)
    set(capture "${CMAKE_CURRENT_BINARY_DIR}/sdl-audio-${channels}.raw")
    add_test(NAME native-audio-sdl-${channels} COMMAND native-audio-sdl ${channels} "${capture}")
    set_tests_properties(native-audio-sdl-${channels} PROPERTIES TIMEOUT 10 ENVIRONMENT
      "SDL_AUDIODRIVER=disk;SDL_AUDIO_DISK_OUTPUT_FILE=${capture}")
  endforeach()
  add_executable(native-directsound-contracts native_directsound_contracts.cpp)
  target_link_libraries(native-directsound-contracts PRIVATE fl-native-audio)
  foreach(mode factory formats)
    add_test(NAME native-directsound-${mode} COMMAND native-directsound-contracts ${mode})
  endforeach()
  foreach(contract com controls)
    set(source "native_audio_${contract}.cpp")
    set_source_files_properties(${source} PROPERTIES COMPILE_DEFINITIONS "main=fl_audio_contract_main")
    add_executable(native-audio-${contract} ${source} native_audio_factory_host.cpp)
    target_link_libraries(native-audio-${contract} PRIVATE fl-native-audio)
    target_compile_options(native-audio-${contract} PRIVATE -fms-extensions -fdeclspec)
  endforeach()
  target_compile_definitions(native-audio-com PRIVATE FL_AUDIO_TEST_NO_ARGS=1)
  add_test(NAME native-audio-com COMMAND native-audio-com)
  foreach(mode mono seek stop)
    add_test(NAME native-audio-controls-${mode} COMMAND native-audio-controls ${mode})
  endforeach()
  if(TARGET fl-audio-alsa)
    add_executable(native-audio-data native_audio_data.cpp)
    target_link_libraries(native-audio-data PRIVATE fl-audio-alsa)
    foreach(mode duplicate static)
      set(capture "${CMAKE_CURRENT_BINARY_DIR}/audio-data-${mode}.raw")
      set(config "${CMAKE_CURRENT_BINARY_DIR}/audio-data-${mode}.conf")
      file(GENERATE OUTPUT "${config}" CONTENT
        "pcm.null { type null }\npcm.capture { type file slave.pcm \"null\" file \"${capture}\" format \"raw\" }\n")
      add_test(NAME native-audio-data-${mode} COMMAND native-audio-data ${mode} "${capture}")
      set_tests_properties(native-audio-data-${mode} PROPERTIES TIMEOUT 10
        ENVIRONMENT "ALSA_CONFIG_PATH=${config}")
    endforeach()
  endif()
endif()

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  add_executable(portable-wide-format portable_wide_format.cpp)
  target_include_directories(portable-wide-format PRIVATE "${PROJECT_SOURCE_DIR}/linux/include")
  add_test(NAME portable-wide-format COMMAND portable-wide-format)
  find_package(Threads REQUIRED)
  add_executable(portable-handles portable_handles.cpp)
  target_include_directories(portable-handles PRIVATE "${PROJECT_SOURCE_DIR}/src/include")
  target_link_libraries(portable-handles PRIVATE Threads::Threads)
  add_test(NAME portable-handles COMMAND portable-handles)
  foreach(module a b)
    add_library(handle-module-${module} MODULE handle_module.cpp)
    target_include_directories(handle-module-${module} PRIVATE "${PROJECT_SOURCE_DIR}/src/include")
    target_link_libraries(handle-module-${module} PRIVATE Threads::Threads)
  endforeach()
  target_compile_definitions(handle-module-a PRIVATE FL_TEST_MODULE_VALUE=17)
  target_compile_definitions(handle-module-b PRIVATE FL_TEST_MODULE_VALUE=29)
  add_executable(handle-module-scope handle_module_scope.cpp)
  target_include_directories(handle-module-scope PRIVATE "${PROJECT_SOURCE_DIR}/src/include")
  target_link_libraries(handle-module-scope PRIVATE Threads::Threads ${CMAKE_DL_LIBS})
  set_target_properties(handle-module-scope PROPERTIES ENABLE_EXPORTS ON)
  add_dependencies(handle-module-scope handle-module-a handle-module-b)
  add_test(NAME handle-module-scope COMMAND handle-module-scope
    "$<TARGET_FILE:handle-module-a>" "$<TARGET_FILE:handle-module-b>")
endif()

if(TARGET fl-linux-platform)
  find_program(FL_LLVM_RC NAMES llvm-rc-19 llvm-rc REQUIRED)
  find_program(FL_LLD_LINK NAMES lld-link-19 lld-link REQUIRED)
  set(pe_fixture "${CMAKE_CURRENT_BINARY_DIR}/resource-fixture.dll")
  add_custom_command(OUTPUT "${pe_fixture}"
    COMMAND "${FL_LLVM_RC}" /c 65001 /fo "${CMAKE_CURRENT_BINARY_DIR}/resource-fixture.res"
      "${CMAKE_CURRENT_SOURCE_DIR}/resources/pe_resources.rc"
    COMMAND "${FL_LLD_LINK}" /dll /noentry /machine:x86 /timestamp:0
      "/out:${pe_fixture}" "${CMAKE_CURRENT_BINARY_DIR}/resource-fixture.res"
    DEPENDS resources/pe_resources.rc resources/resource_text.bin
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/resources" VERBATIM)
  add_custom_target(pe-resource-fixture DEPENDS "${pe_fixture}")
  add_executable(native-pe-resources native_pe_resources.cpp)
  target_link_libraries(native-pe-resources PRIVATE fl-pe-resources)
  add_dependencies(native-pe-resources pe-resource-fixture)
  add_test(NAME native-pe-resources COMMAND native-pe-resources "${pe_fixture}")
  add_executable(native-resource-module native_resource_module.cpp)
  target_link_libraries(native-resource-module PRIVATE fl-linux-platform)
  add_dependencies(native-resource-module pe-resource-fixture)
  add_test(NAME native-resource-module COMMAND native-resource-module "${pe_fixture}")
  add_executable(native-client-ids native_client_ids.cpp
    "${PROJECT_SOURCE_DIR}/src/freelancer/Client/ids_resources.cpp")
  target_include_directories(native-client-ids PRIVATE
    "${PROJECT_SOURCE_DIR}/src/include" "${PROJECT_SOURCE_DIR}/src/freelancer/Client")
  target_compile_options(native-client-ids PRIVATE -fms-extensions -fdeclspec)
  target_link_libraries(native-client-ids PRIVATE fl-linux-platform)
  add_dependencies(native-client-ids pe-resource-fixture)
  add_test(NAME native-client-ids COMMAND native-client-ids "${pe_fixture}")
  find_program(FL_XVFB_RUN NAMES xvfb-run REQUIRED)
  foreach(probe native-window-contracts native-window-sdk)
    string(REPLACE "-" "_" source "${probe}")
    add_executable(${probe} "${source}.cpp")
    target_link_libraries(${probe} PRIVATE fl-linux-platform PkgConfig::SDL3)
    target_compile_options(${probe} PRIVATE -fms-extensions -fdeclspec)
    add_test(NAME ${probe} COMMAND "${FL_XVFB_RUN}" -a -s
      "-screen 0 1600x1080x24 -nolisten tcp" "$<TARGET_FILE:${probe}>")
    # Headless probes have no session bus. Do not disable any sanitizer checks.
    set_tests_properties(${probe} PROPERTIES TIMEOUT 40 ENVIRONMENT
      "DBUS_SESSION_BUS_ADDRESS=unix:path=/dev/null;SDL_VIDEODRIVER=x11")
  endforeach()
  # Optional physical-key integration test; the SDL event contract above is
  # also covered without XTest in native-window-sdk.
  find_path(FL_TEST_XTST_INCLUDE X11/extensions/XTest.h)
  find_library(FL_TEST_X11_LIBRARY NAMES X11)
  find_library(FL_TEST_XTST_LIBRARY NAMES Xtst)
  if(FL_TEST_XTST_INCLUDE AND FL_TEST_X11_LIBRARY AND FL_TEST_XTST_LIBRARY)
    add_executable(native-numpad native_numpad.cpp)
    target_include_directories(native-numpad PRIVATE "${FL_TEST_XTST_INCLUDE}")
    target_link_libraries(native-numpad PRIVATE fl-linux-platform PkgConfig::SDL3
      "${FL_TEST_X11_LIBRARY}" "${FL_TEST_XTST_LIBRARY}")
    target_compile_options(native-numpad PRIVATE -fms-extensions -fdeclspec)
    add_test(NAME native-numpad COMMAND "${FL_XVFB_RUN}" -a -s
      "-screen 0 1600x1080x24 -nolisten tcp" "$<TARGET_FILE:native-numpad>")
    set_tests_properties(native-numpad PROPERTIES TIMEOUT 60 ENVIRONMENT
      "DBUS_SESSION_BUS_ADDRESS=unix:path=/dev/null;SDL_VIDEODRIVER=x11")
    if(TARGET Common)
      add_executable(native-focus-boundary native_focus_boundary.cpp)
      target_include_directories(native-focus-boundary PRIVATE "${FL_TEST_XTST_INCLUDE}"
        "${PROJECT_SOURCE_DIR}/src/include")
      target_link_libraries(native-focus-boundary PRIVATE Common fl-linux-platform
        PkgConfig::SDL3 "${FL_TEST_X11_LIBRARY}" "${FL_TEST_XTST_LIBRARY}")
      target_compile_options(native-focus-boundary PRIVATE -fms-extensions -fdeclspec)
      add_test(NAME native-focus-boundary COMMAND "${FL_XVFB_RUN}" -a -s
        "-screen 0 1280x800x24 -nolisten tcp" "$<TARGET_FILE:native-focus-boundary>")
      set_tests_properties(native-focus-boundary PROPERTIES TIMEOUT 60 ENVIRONMENT
        "DBUS_SESSION_BUS_ADDRESS=unix:path=/dev/null;SDL_VIDEODRIVER=x11;SDL_AUDIODRIVER=dummy")
    endif()
  endif()
  add_executable(native-dialog-contracts native_dialog_contracts.cpp)
  target_link_libraries(native-dialog-contracts PRIVATE fl-linux-platform)
  add_test(NAME native-dialog-contracts COMMAND native-dialog-contracts)
  set_tests_properties(native-dialog-contracts PROPERTIES TIMEOUT 10)
  add_test(NAME native-dialog-gui COMMAND "${FL_XVFB_RUN}" -a -s
    "-screen 0 1600x1080x24 -nolisten tcp" "${Python3_EXECUTABLE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/native_dialog_gui.py" "$<TARGET_FILE:native-dialog-contracts>")
  set_tests_properties(native-dialog-gui PROPERTIES TIMEOUT 90 ENVIRONMENT
    "DBUS_SESSION_BUS_ADDRESS=unix:path=/dev/null;SDL_VIDEODRIVER=x11")
  add_executable(native-data-path-resolver native_data_path_resolver.cpp)
  target_link_libraries(native-data-path-resolver PRIVATE fl-linux-platform)
  add_test(NAME native-data-path-resolver COMMAND native-data-path-resolver)
  add_executable(native-path-symlinks native_path_symlinks.cpp)
  target_link_libraries(native-path-symlinks PRIVATE fl-linux-platform)
  add_test(NAME native-path-symlinks COMMAND native-path-symlinks)
  add_executable(native-registry native_registry.cpp)
  target_link_libraries(native-registry PRIVATE fl-linux-platform)
  add_test(NAME native-registry COMMAND native-registry)
  set_tests_properties(native-registry PROPERTIES TIMEOUT 10)
  add_executable(native-event-leases native_event_leases.cpp)
  target_link_libraries(native-event-leases PRIVATE fl-linux-platform Threads::Threads ${CMAKE_DL_LIBS})
  add_test(NAME native-event-leases COMMAND native-event-leases)
  set_tests_properties(native-event-leases PROPERTIES TIMEOUT 20)
  add_executable(platform-contracts platform_contracts.cpp)
  target_link_libraries(platform-contracts PRIVATE fl-linux-platform)
  add_test(NAME platform-contracts COMMAND platform-contracts)
  set_tests_properties(platform-contracts PROPERTIES TIMEOUT 20)
  add_executable(platform-crt platform_crt.cpp)
  target_link_libraries(platform-crt PRIVATE fl-linux-platform)
  add_test(NAME platform-crt COMMAND platform-crt)
  add_executable(d3d8-boundary d3d8_boundary_probe.cpp)
  target_include_directories(d3d8-boundary PRIVATE "${PROJECT_SOURCE_DIR}/src/include")
  target_link_libraries(d3d8-boundary PRIVATE fl-linux-platform)
  add_test(NAME d3d8-boundary COMMAND d3d8-boundary)
  if(FL_DXVK_D3D8_LIBRARY)
    if(NOT EXISTS "${FL_DXVK_D3D8_LIBRARY}")
      message(FATAL_ERROR "FL_DXVK_D3D8_LIBRARY does not exist")
    endif()
    get_filename_component(dxvk_directory "${FL_DXVK_D3D8_LIBRARY}" DIRECTORY)
    add_executable(native-dxvk-device native_dxvk_device.cpp)
    target_include_directories(native-dxvk-device PRIVATE "${PROJECT_SOURCE_DIR}/src/include")
    target_link_libraries(native-dxvk-device PRIVATE fl-linux-platform PkgConfig::SDL3 ${CMAKE_DL_LIBS})
    if(TARGET fl-d3dx8)
      target_link_libraries(native-dxvk-device PRIVATE fl-d3dx8)
      target_compile_definitions(native-dxvk-device PRIVATE FL_TEST_D3DX8)
    endif()
    add_test(NAME native-dxvk-device COMMAND "${FL_XVFB_RUN}" -a
      -s "-screen 0 1600x1080x24 -nolisten tcp"
      "$<TARGET_FILE:native-dxvk-device>" "${FL_DXVK_D3D8_LIBRARY}")
    set_tests_properties(native-dxvk-device PROPERTIES TIMEOUT 45 LABELS "gpu"
      ENVIRONMENT "DXVK_WSI_DRIVER=SDL3;SDL_VIDEODRIVER=x11;DBUS_SESSION_BUS_ADDRESS=unix:path=/dev/null;LD_LIBRARY_PATH=${dxvk_directory}")
  endif()
  if(CMAKE_SIZEOF_VOID_P EQUAL 4)
    add_executable(ui-owned-storage ui_owned_storage.cpp)
    target_include_directories(ui-owned-storage PRIVATE
      "${PROJECT_SOURCE_DIR}/src/include" "${PROJECT_SOURCE_DIR}/src/IVP"
      "${PROJECT_SOURCE_DIR}/src/freelancer/Client")
    # This heap-ownership unit must not load unrelated process-global SDL
    # containers before main and count their allocations as slot allocations.
    target_include_directories(ui-owned-storage PRIVATE
      "${PROJECT_SOURCE_DIR}/linux/include"
      "${PROJECT_SOURCE_DIR}/third_party/directx-headers")
    target_compile_options(ui-owned-storage PRIVATE -fms-extensions -fdeclspec -Wno-invalid-offsetof)
    add_test(NAME ui-owned-storage COMMAND ui-owned-storage)
    add_executable(core-abi core_abi.cpp)
    target_include_directories(core-abi PRIVATE "${PROJECT_SOURCE_DIR}/src/include")
    target_link_libraries(core-abi PRIVATE fl-linux-platform)
    target_compile_options(core-abi PRIVATE -fms-extensions)
    add_test(NAME core-abi COMMAND core-abi)
    add_executable(game-abi game_abi.cpp)
    target_include_directories(game-abi PRIVATE "${PROJECT_SOURCE_DIR}/src/include"
      "${PROJECT_SOURCE_DIR}/src/freelancer/Client")
    target_link_libraries(game-abi PRIVATE fl-linux-platform)
    target_compile_options(game-abi PRIVATE -fms-extensions -Wno-invalid-offsetof)
    add_test(NAME game-abi COMMAND game-abi)
    add_executable(platform-fp platform_fp.cpp)
    target_include_directories(platform-fp PRIVATE "${PROJECT_SOURCE_DIR}/src/include")
    target_link_libraries(platform-fp PRIVATE fl-linux-platform)
    target_compile_options(platform-fp PRIVATE -frounding-math -ffp-contract=off)
    add_test(NAME platform-fp COMMAND platform-fp)
    add_executable(native-login-packet native_login_packet.cpp
      "${PROJECT_SOURCE_DIR}/src/RemoteClient/rpc_client_packet_base.cpp"
      "${PROJECT_SOURCE_DIR}/src/RemoteCommon/remote_login_packet.cpp"
      "${PROJECT_SOURCE_DIR}/src/RemoteCommon/remote_wire_stats.cpp")
    target_include_directories(native-login-packet PRIVATE "${PROJECT_SOURCE_DIR}/src/include")
    target_compile_options(native-login-packet PRIVATE -fms-extensions -fdeclspec)
    target_link_libraries(native-login-packet PRIVATE fl-linux-platform)
    add_test(NAME native-login-packet COMMAND native-login-packet)
  endif()
endif()

if(TARGET RP8)
  add_executable(native-rp8-module native_rp8_module.cpp)
  target_include_directories(native-rp8-module PRIVATE
    "${PROJECT_SOURCE_DIR}/src/RP8" "${PROJECT_SOURCE_DIR}/src/include"
    "${PROJECT_SOURCE_DIR}/src/TexConvert")
  target_compile_options(native-rp8-module PRIVATE -fms-extensions -fdeclspec)
  target_link_libraries(native-rp8-module PRIVATE dacom fl-linux-platform PkgConfig::SDL3)
  add_dependencies(native-rp8-module RP8)
  add_test(NAME native-rp8-module COMMAND native-rp8-module "${FL_BIN_DIR}")
  set_tests_properties(native-rp8-module PROPERTIES TIMEOUT 20)
  add_dependencies(native-rp8-module ReadFile x86math)
  add_test(NAME native-rp8-frame COMMAND "${FL_XVFB_RUN}" -a
    -s "-screen 0 1600x1080x24 -nolisten tcp"
    "$<TARGET_FILE:native-rp8-module>" "${FL_BIN_DIR}" --frame)
  set_tests_properties(native-rp8-frame PROPERTIES TIMEOUT 45 LABELS "gpu"
    FAIL_REGULAR_EXPRESSION "ConvertFormat: Unknown format encountered: (943800644|1347371332)"
    ENVIRONMENT "DXVK_WSI_DRIVER=SDL3;SDL_VIDEODRIVER=x11;DBUS_SESSION_BUS_ADDRESS=unix:path=/dev/null")
endif()

if(TARGET fl-d3dx8)
  add_executable(native-d3dx8-codecs native_d3dx8_codecs.cpp)
  target_include_directories(native-d3dx8-codecs PRIVATE "${PROJECT_SOURCE_DIR}/src/include")
  target_link_libraries(native-d3dx8-codecs PRIVATE fl-d3dx8 PkgConfig::SDL3 ${CMAKE_DL_LIBS})
  add_test(NAME native-d3dx8-codecs COMMAND native-d3dx8-codecs)
  if(FL_DXVK_D3D8_LIBRARY)
    add_test(NAME native-d3dx8-codecs-gpu COMMAND "${FL_XVFB_RUN}" -a
      -s "-screen 0 1600x1080x24 -nolisten tcp"
      "$<TARGET_FILE:native-d3dx8-codecs>" "${FL_DXVK_D3D8_LIBRARY}")
    set_tests_properties(native-d3dx8-codecs-gpu PROPERTIES TIMEOUT 45 LABELS "gpu"
      ENVIRONMENT "DXVK_WSI_DRIVER=SDL3;SDL_VIDEODRIVER=x11;DBUS_SESSION_BUS_ADDRESS=unix:path=/dev/null;LD_LIBRARY_PATH=${dxvk_directory}")
  endif()
  foreach(probe dds_masks formats)
    add_executable(native-d3dx8-${probe} native_d3dx8_${probe}.cpp)
    target_include_directories(native-d3dx8-${probe} PRIVATE "${PROJECT_SOURCE_DIR}/src/include")
    target_link_libraries(native-d3dx8-${probe} PRIVATE fl-d3dx8)
    add_test(NAME native-d3dx8-${probe} COMMAND native-d3dx8-${probe})
  endforeach()
endif()

if(TARGET dacom)
  add_executable(native-rp8-host native_rp8_host.cpp)
  target_include_directories(native-rp8-host PRIVATE "${PROJECT_SOURCE_DIR}/src/RP8" "${PROJECT_SOURCE_DIR}/src/include")
  target_compile_options(native-rp8-host PRIVATE -fms-extensions -fdeclspec)
  target_link_libraries(native-rp8-host PRIVATE fl-linux-platform)
  add_test(NAME native-rp8-host COMMAND native-rp8-host)
  add_executable(native-render-components native_render_components.cpp)
  target_compile_options(native-render-components PRIVATE -fms-extensions -fdeclspec -frounding-math)
  target_include_directories(native-render-components PRIVATE "${PROJECT_SOURCE_DIR}/src/include" "${PROJECT_SOURCE_DIR}/src/alchemy")
  target_include_directories(native-render-components PRIVATE "${PROJECT_SOURCE_DIR}/src/Deformable2")
  target_link_libraries(native-render-components PRIVATE alchemy dacom fl-linux-platform)
  add_dependencies(native-render-components ReadFile x86math EngBase system luaprofile Thorn
    RendComp Shading flmaterials ximage Deformable2)
  add_test(NAME native-render-components COMMAND native-render-components "$<TARGET_FILE_DIR:alchemy>")
  add_executable(native-scripts native_scripts.cpp)
  target_compile_options(native-scripts PRIVATE -fms-extensions -fdeclspec)
  target_include_directories(native-scripts PRIVATE "${PROJECT_SOURCE_DIR}/src/include")
  target_link_libraries(native-scripts PRIVATE dacom fl-linux-platform)
  add_dependencies(native-scripts ReadFile Thorn luaprofile x86math)
  add_test(NAME native-scripts COMMAND native-scripts "$<TARGET_FILE_DIR:Thorn>")
  add_executable(native-rpclocal native_rpclocal.cpp)
  target_compile_options(native-rpclocal PRIVATE -fms-extensions -fdeclspec)
  target_include_directories(native-rpclocal PRIVATE "${PROJECT_SOURCE_DIR}/src/rpclocal")
  target_link_libraries(native-rpclocal PRIVATE rpclocal Common)
  add_dependencies(native-rpclocal Server)
  add_test(NAME native-rpclocal COMMAND native-rpclocal "$<TARGET_FILE_DIR:rpclocal>")
  add_executable(native-reputation-save native_reputation_save.cpp)
  target_include_directories(native-reputation-save PRIVATE "${PROJECT_SOURCE_DIR}/src/include")
  target_compile_options(native-reputation-save PRIVATE -fms-extensions -fdeclspec)
  target_link_libraries(native-reputation-save PRIVATE Server Common DALib dacom)
  add_test(NAME native-reputation-save COMMAND native-reputation-save)
  # Watchable/BaseWatcher + CommReferrable + MarshalBuffer layout family check
  # (results/amd64-watchable-layout-6c231f7, baseline 5912463): intrusive watcher
  # chain semantics, wire-format goldens, LP64 get_U32 slot fix, clone path.
  add_executable(native-watchable-layout native_watchable_layout.cpp)
  target_include_directories(native-watchable-layout PRIVATE "${PROJECT_SOURCE_DIR}/src/include")
  target_compile_options(native-watchable-layout PRIVATE -fms-extensions -fdeclspec)
  target_link_libraries(native-watchable-layout PRIVATE Common)
  add_test(NAME native-watchable-layout COMMAND native-watchable-layout)
  add_executable(native-reputation-layout native_reputation_layout.cpp)
  target_include_directories(native-reputation-layout PRIVATE "${PROJECT_SOURCE_DIR}/src/include")
  target_compile_options(native-reputation-layout PRIVATE -fms-extensions -fdeclspec)
  target_link_libraries(native-reputation-layout PRIVATE Common)
  add_test(NAME native-reputation-layout COMMAND native-reputation-layout)
  add_executable(native-save-writer native_save_writer.cpp)
  target_include_directories(native-save-writer PRIVATE "${PROJECT_SOURCE_DIR}/src/include")
  target_compile_options(native-save-writer PRIVATE -fms-extensions -fdeclspec)
  target_link_libraries(native-save-writer PRIVATE Server Common DALib dacom)
  add_test(NAME native-save-writer COMMAND native-save-writer)
  add_executable(native-server-content native_server_content.cpp)
  target_include_directories(native-server-content PRIVATE "${PROJECT_SOURCE_DIR}/src/Content")
  target_compile_options(native-server-content PRIVATE -fms-extensions -fdeclspec)
  target_link_libraries(native-server-content PRIVATE Server Common DALib dacom)
  target_link_options(native-server-content PRIVATE -Wl,--wrap=rand -Wl,--wrap=srand)
  add_dependencies(native-server-content Content ReadFile x86math EngBase system)
  add_test(NAME native-server-content COMMAND native-server-content "$<TARGET_FILE_DIR:Content>")
  add_executable(native-server-fuse-exit native_server_fuse_exit.cpp)
  target_link_libraries(native-server-fuse-exit PRIVATE Common fl-linux-platform ${CMAKE_DL_LIBS})
  target_compile_options(native-server-fuse-exit PRIVATE -fms-extensions -fdeclspec)
  target_include_directories(native-server-fuse-exit PRIVATE "${PROJECT_SOURCE_DIR}/src/IVP")
  add_dependencies(native-server-fuse-exit Server)
  add_test(NAME native-server-fuse-exit COMMAND native-server-fuse-exit
    "$<TARGET_FILE:Server>" "${CMAKE_CURRENT_SOURCE_DIR}/resources/server_fuse.ini")
  add_executable(native-optional-network native_optional_network.cpp)
  target_compile_options(native-optional-network PRIVATE -fms-extensions -fdeclspec)
  target_include_directories(native-optional-network PRIVATE "${PROJECT_SOURCE_DIR}/src/include")
  target_link_libraries(native-optional-network PRIVATE DALib fl-linux-platform)
  add_test(NAME native-optional-network COMMAND native-optional-network)
  set_tests_properties(native-optional-network PROPERTIES TIMEOUT 15)
  add_executable(native-common native_common.cpp)
  target_compile_options(native-common PRIVATE -fms-extensions -fdeclspec)
  target_include_directories(native-common PRIVATE "${PROJECT_SOURCE_DIR}/src/DALib")
  target_link_libraries(native-common PRIVATE Common DALib fl-zlib)
  target_link_options(native-common PRIVATE -Wl,--wrap=rand -Wl,--wrap=srand)
  add_test(NAME native-common COMMAND native-common)
  add_executable(native-thorn-random native_thorn_random.c
    "${PROJECT_SOURCE_DIR}/src/Thorn/ThornModernAdapters.cpp" $<TARGET_OBJECTS:fl-Thorn-vm>)
  target_include_directories(native-thorn-random PRIVATE "${PROJECT_SOURCE_DIR}/src/Thorn/lua32/include" "${PROJECT_SOURCE_DIR}/src/include")
  target_compile_options(native-thorn-random PRIVATE -fms-extensions -fdeclspec)
  target_link_libraries(native-thorn-random PRIVATE fl-linux-platform m)
  target_link_options(native-thorn-random PRIVATE -Wl,--wrap=rand -Wl,--wrap=srand)
  add_test(NAME native-thorn-random COMMAND native-thorn-random)
  add_executable(native-game-random-isolation native_game_random_isolation.cpp)
  target_compile_options(native-game-random-isolation PRIVATE -fms-extensions -fdeclspec)
  target_link_libraries(native-game-random-isolation PRIVATE Common fl-linux-platform)
  add_test(NAME native-game-random-isolation COMMAND native-game-random-isolation)
  add_executable(native-com native_com.cpp)
  target_link_libraries(native-com PRIVATE fl-linux-platform Threads::Threads)
  add_test(NAME native-com COMMAND native-com)
  add_executable(legacy-dx-abi legacy_dx_abi.cpp)
  target_compile_options(legacy-dx-abi PRIVATE -fms-extensions -fdeclspec)
  target_include_directories(legacy-dx-abi PRIVATE "${PROJECT_SOURCE_DIR}/src/include")
  target_link_libraries(legacy-dx-abi PRIVATE fl-linux-platform)
  add_test(NAME legacy-dx-abi COMMAND legacy-dx-abi)
  add_executable(native-game-fonts native_game_fonts.cpp)
  target_link_libraries(native-game-fonts PRIVATE fl-linux-platform fontconfig)
  foreach(mode present missing)
    add_test(NAME native-game-fonts-${mode} COMMAND native-game-fonts ${mode})
  endforeach()
  add_executable(native-gdi native_gdi.cpp)
  target_compile_options(native-gdi PRIVATE -fms-extensions -fdeclspec)
  target_link_libraries(native-gdi PRIVATE Common)
  add_test(NAME native-gdi COMMAND native-gdi)
  add_executable(native-client-rdl native_client_rdl.cpp
    "${PROJECT_SOURCE_DIR}/src/freelancer/Client/ids_rdl.cpp"
    "${PROJECT_SOURCE_DIR}/src/freelancer/Client/ids_resources.cpp")
  target_include_directories(native-client-rdl PRIVATE "${PROJECT_SOURCE_DIR}/src/Common"
    "${PROJECT_SOURCE_DIR}/src/freelancer/Client")
  target_compile_options(native-client-rdl PRIVATE -fms-extensions -fdeclspec)
  target_link_libraries(native-client-rdl PRIVATE Common)
  add_dependencies(native-client-rdl pe-resource-fixture)
  add_test(NAME native-client-rdl COMMAND native-client-rdl "${pe_fixture}")
  add_executable(native-rdl native_rdl.cpp)
  target_include_directories(native-rdl PRIVATE "${PROJECT_SOURCE_DIR}/src/Common")
  target_compile_options(native-rdl PRIVATE -fms-extensions -fdeclspec)
  target_link_libraries(native-rdl PRIVATE Common)
  add_test(NAME native-rdl COMMAND native-rdl)
  add_executable(native-chat-space native_chat_space.cpp)
  target_include_directories(native-chat-space PRIVATE "${PROJECT_SOURCE_DIR}/src/include")
  add_test(NAME native-chat-space COMMAND native-chat-space)
  add_executable(native-binary-rdl native_binary_rdl.cpp)
  target_include_directories(native-binary-rdl PRIVATE "${PROJECT_SOURCE_DIR}/src/Common")
  target_compile_options(native-binary-rdl PRIVATE -fms-extensions -fdeclspec)
  target_link_libraries(native-binary-rdl PRIVATE Common)
  add_test(NAME native-binary-rdl COMMAND native-binary-rdl)
  add_executable(native-richtext-layout native_richtext_layout.cpp)
  target_include_directories(native-richtext-layout PRIVATE "${PROJECT_SOURCE_DIR}/src/Common")
  target_compile_options(native-richtext-layout PRIVATE -fms-extensions -fdeclspec)
  target_link_libraries(native-richtext-layout PRIVATE Common)
  add_test(NAME native-richtext-layout COMMAND native-richtext-layout)
  add_executable(core-modules core_modules.cpp)
  target_include_directories(core-modules PRIVATE "${PROJECT_SOURCE_DIR}/src/include")
  target_compile_options(core-modules PRIVATE -fms-extensions)
  target_link_libraries(core-modules PRIVATE dacom fl-linux-platform)
  add_dependencies(core-modules ReadFile x86math EngBase system)
  add_test(NAME core-modules COMMAND core-modules "$<TARGET_FILE_DIR:dacom>")
  set_tests_properties(core-modules PROPERTIES TIMEOUT 20)
endif()

if(TARGET import-game-resources)
  set(pack_fixture_root "${CMAKE_CURRENT_BINARY_DIR}/game-resource-fixture")
  set(pack_fixture "${pack_fixture_root}/RESOURCES/Resource-Fixture.flres")
  add_custom_command(OUTPUT "${pack_fixture}"
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${pack_fixture_root}/RESOURCES"
    COMMAND "$<TARGET_FILE:import-game-resources>" "${pe_fixture}" "${pack_fixture}"
    DEPENDS import-game-resources "${pe_fixture}" VERBATIM)
  add_custom_target(game-resource-pack-fixture DEPENDS "${pack_fixture}")
  add_executable(native-project-resources native_project_resources.cpp
    "${PROJECT_SOURCE_DIR}/src/freelancer/Client/ids_resources.cpp")
  target_include_directories(native-project-resources PRIVATE
    "${PROJECT_SOURCE_DIR}/src/include" "${PROJECT_SOURCE_DIR}/src/freelancer/Client")
  target_compile_options(native-project-resources PRIVATE -fms-extensions -fdeclspec)
  target_link_libraries(native-project-resources PRIVATE fl-linux-platform fl-pe-resources)
  add_dependencies(native-project-resources game-resource-pack-fixture)
  add_test(NAME native-project-resources COMMAND native-project-resources
    "${pack_fixture_root}/DATA" "${pe_fixture}" "${pack_fixture}")
endif()

if(TARGET imeui)
  add_executable(native-imeui native_imeui.cpp)
  target_include_directories(native-imeui PRIVATE
    "${PROJECT_SOURCE_DIR}/src/include" "${PROJECT_SOURCE_DIR}/src/imeui")
  target_compile_options(native-imeui PRIVATE -fms-extensions -fdeclspec)
  target_link_libraries(native-imeui PRIVATE imeui fl-linux-platform PkgConfig::SDL3)
  add_test(NAME native-imeui COMMAND "${FL_XVFB_RUN}" -a -s
    "-screen 0 1600x1080x24 -nolisten tcp" "$<TARGET_FILE:native-imeui>")
  set_tests_properties(native-imeui PROPERTIES TIMEOUT 40
    WORKING_DIRECTORY "${FL_BIN_DIR}" ENVIRONMENT
    "DBUS_SESSION_BUS_ADDRESS=unix:path=/dev/null;SDL_VIDEODRIVER=x11")
  add_test(NAME native-client-help COMMAND "$<TARGET_FILE:freelancer>" --help)
  set_tests_properties(native-client-help PROPERTIES TIMEOUT 20)
  add_test(NAME native-client-data COMMAND "${Python3_EXECUTABLE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/native_client_data.py" "$<TARGET_FILE:freelancer>")
  set_tests_properties(native-client-data PROPERTIES TIMEOUT 150)
endif()

if(TARGET fl-client-license)
  add_executable(native-license-probe native_license_probe.cpp)
  target_link_libraries(native-license-probe PRIVATE fl-client-license)
  add_test(NAME native-license-errors COMMAND "${Python3_EXECUTABLE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/native_license_errors.py" "$<TARGET_FILE:native-license-probe>")
  add_test(NAME native-license-gui COMMAND "${FL_XVFB_RUN}" -a -s
    "-screen 0 1600x1080x24 -nolisten tcp" "${Python3_EXECUTABLE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/native_license_gui.py" "$<TARGET_FILE:native-license-probe>")
  set_tests_properties(native-license-errors PROPERTIES TIMEOUT 35)
  set_tests_properties(native-license-gui PROPERTIES TIMEOUT 80 ENVIRONMENT
    "DBUS_SESSION_BUS_ADDRESS=unix:path=/dev/null;GDK_BACKEND=x11;GTK_A11Y=none")

  find_program(FL_UNRTF_EXECUTABLE NAMES unrtf)
  if(FL_UNRTF_EXECUTABLE)
    add_test(NAME native-eula-text COMMAND "${Python3_EXECUTABLE}"
      "${CMAKE_CURRENT_SOURCE_DIR}/native_eula_text.py"
      "${PROJECT_SOURCE_DIR}/linux/tools/generate_eula_text.py"
      "${FL_UNRTF_EXECUTABLE}")
  endif()
endif()

if(TARGET fl-client-objects AND TARGET RP8)
  add_executable(native-font-consumer native_font_consumer.cpp
    "${PROJECT_SOURCE_DIR}/linux/src/client_startup.cpp")
  target_include_directories(native-font-consumer PRIVATE "${PROJECT_SOURCE_DIR}/src/include"
    "${PROJECT_SOURCE_DIR}/src/RP8"
    "${PROJECT_SOURCE_DIR}/src/freelancer/Client")
  target_compile_options(native-font-consumer PRIVATE -fms-extensions -fdeclspec)
  target_link_libraries(native-font-consumer PRIVATE fl-client-objects Common DALib dacom imeui
    fl-linux-platform fl-client-license fl-client-audio PkgConfig::SDL3)
  target_link_options(native-font-consumer PRIVATE -Wl,--no-undefined)
  set_target_properties(native-font-consumer PROPERTIES ENABLE_EXPORTS ON)
  add_dependencies(native-font-consumer RP8 ReadFile x86math)
  add_test(NAME native-font-consumer COMMAND "${FL_XVFB_RUN}" -a
    -s "-screen 0 1600x1080x24 -nolisten tcp"
    "$<TARGET_FILE:native-font-consumer>" "${FL_BIN_DIR}")
  set_tests_properties(native-font-consumer PROPERTIES TIMEOUT 45 LABELS "gpu"
    ENVIRONMENT "DXVK_WSI_DRIVER=SDL3;SDL_VIDEODRIVER=x11;DBUS_SESSION_BUS_ADDRESS=unix:path=/dev/null")

  # PLAN crash-followup-v2 item 2: the real NN_Error modal driving the wrapped-font consumer
  # chain (NnError::Create -> SubHeader binding -> NnTextControl::SetText -> NnError::Draw ->
  # FontStringRebuild -> FontStringWordWrap line storage) on the actual RP8 device, with the
  # FHudWideText primitives, repeated rebuilds, font swap and Win3D/font teardown.
  add_executable(native-font-modal native_font_modal.cpp
    "${PROJECT_SOURCE_DIR}/linux/src/client_startup.cpp")
  target_include_directories(native-font-modal PRIVATE "${PROJECT_SOURCE_DIR}/src/include"
    "${PROJECT_SOURCE_DIR}/src/RP8"
    "${PROJECT_SOURCE_DIR}/src/freelancer/Client")
  target_compile_options(native-font-modal PRIVATE -fms-extensions -fdeclspec)
  target_link_libraries(native-font-modal PRIVATE fl-client-objects Common DALib dacom imeui
    fl-linux-platform fl-client-license fl-client-audio PkgConfig::SDL3)
  target_link_options(native-font-modal PRIVATE -Wl,--no-undefined)
  set_target_properties(native-font-modal PROPERTIES ENABLE_EXPORTS ON)
  add_dependencies(native-font-modal RP8 ReadFile x86math EngBase system Deformable2 Shading
    RendComp alchemy ximage flmaterials)
  add_test(NAME native-font-modal COMMAND "${FL_XVFB_RUN}" -a
    -s "-screen 0 1600x1080x24 -nolisten tcp"
    "$<TARGET_FILE:native-font-modal>" "${FL_BIN_DIR}")
  set_tests_properties(native-font-modal PROPERTIES TIMEOUT 60 LABELS "gpu"
    ENVIRONMENT
    "DXVK_WSI_DRIVER=SDL3;SDL_VIDEODRIVER=x11;DBUS_SESSION_BUS_ADDRESS=unix:path=/dev/null"
  )
endif()

if(TARGET fl-client-objects AND TARGET Common AND TARGET DALib AND TARGET Server AND TARGET RP8)
  add_executable(native-data-path-data-root native_data_path_data_root.cpp
    "${PROJECT_SOURCE_DIR}/linux/src/client_startup.cpp")
  target_include_directories(native-data-path-data-root PRIVATE
    "${PROJECT_SOURCE_DIR}/src/include"
    "${PROJECT_SOURCE_DIR}/src/RP8"
    "${PROJECT_SOURCE_DIR}/src/freelancer/Client")
  target_compile_options(native-data-path-data-root PRIVATE -fms-extensions -fdeclspec)
  target_link_libraries(native-data-path-data-root PRIVATE
    fl-client-objects Common DALib dacom Server imeui fl-linux-platform
    fl-client-license fl-client-audio PkgConfig::SDL3)
  target_link_options(native-data-path-data-root PRIVATE -Wl,--no-undefined)
  set_target_properties(native-data-path-data-root PROPERTIES ENABLE_EXPORTS ON)
  add_dependencies(native-data-path-data-root RP8 ReadFile x86math)
  foreach(mode preferences server)
    add_test(NAME native-data-path-${mode} COMMAND native-data-path-data-root
      ${mode} "${FL_BIN_DIR}")
    set_tests_properties(native-data-path-${mode} PROPERTIES TIMEOUT 30)
  endforeach()
endif()

if(TARGET EngBase AND TARGET system)
  add_executable(native-engine-aggregation native_engine_aggregation.cpp)
  target_include_directories(native-engine-aggregation PRIVATE "${PROJECT_SOURCE_DIR}/src/include")
  target_link_libraries(native-engine-aggregation PRIVATE dacom fl-linux-platform)
  target_compile_options(native-engine-aggregation PRIVATE -fms-extensions -fdeclspec)
  add_dependencies(native-engine-aggregation EngBase system ReadFile x86math)
  add_test(NAME native-engine-aggregation COMMAND native-engine-aggregation "${FL_BIN_DIR}")
  set_tests_properties(native-engine-aggregation PROPERTIES TIMEOUT 15)
endif()

if(TARGET RP8 AND TARGET EngBase AND TARGET Deformable2 AND TARGET RendComp AND TARGET flmaterials)
  add_executable(native-engine-facet-lifetime native_engine_facet_lifetime.cpp)
  target_include_directories(native-engine-facet-lifetime PRIVATE "${PROJECT_SOURCE_DIR}/src/include")
  target_link_libraries(native-engine-facet-lifetime PRIVATE dacom fl-linux-platform)
  target_compile_options(native-engine-facet-lifetime PRIVATE -fms-extensions -fdeclspec)
  add_dependencies(native-engine-facet-lifetime freelancer ReadFile x86math EngBase system RP8
    SoundManager SoundStreamer Deformable2 Thorn Shading RendComp alchemy ximage flmaterials)
  add_test(NAME native-engine-facet-lifetime COMMAND native-engine-facet-lifetime "${FL_BIN_DIR}")
  set_tests_properties(native-engine-facet-lifetime PROPERTIES TIMEOUT 20)

  add_executable(native-dalib-lifecycle native_dalib_lifecycle.cpp)
  target_include_directories(native-dalib-lifecycle PRIVATE "${PROJECT_SOURCE_DIR}/src/include")
  target_compile_options(native-dalib-lifecycle PRIVATE -fms-extensions -fdeclspec)
  target_link_libraries(native-dalib-lifecycle PRIVATE DALib dacom fl-linux-platform
    fl-client-audio PkgConfig::SDL3)
  add_dependencies(native-dalib-lifecycle native-engine-facet-lifetime)
  foreach(mode success no-device-continue no-device-abort)
    if(mode STREQUAL "success")
      set(audio_driver disk)
    else()
      set(audio_driver fl-no-such-audio-driver)
    endif()
    add_test(NAME native-dalib-${mode} COMMAND native-dalib-lifecycle "${FL_BIN_DIR}" ${mode})
    set_tests_properties(native-dalib-${mode} PROPERTIES TIMEOUT 25 ENVIRONMENT
      "SDL_VIDEODRIVER=dummy;SDL_AUDIODRIVER=${audio_driver};SDL_AUDIO_DISK_OUTPUT_FILE=${CMAKE_CURRENT_BINARY_DIR}/dalib-${mode}.raw")
  endforeach()
endif()

if(TARGET fl-client-objects AND TARGET SoundManager AND TARGET SoundStreamer)
  set(client_sound_fixtures "${CMAKE_CURRENT_BINARY_DIR}/client-sound-fixtures")
  add_custom_command(OUTPUT "${client_sound_fixtures}/sound_arch.ini"
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/generate_client_sound_fixtures.py"
      "${acm_fixture}" "${acm_stereo_fixture}" "${client_sound_fixtures}"
    DEPENDS generate_client_sound_fixtures.py native-acm-fixture native-acm-stereo-fixture
      "${acm_fixture}" "${acm_stereo_fixture}" VERBATIM)
  add_custom_target(native-client-sound-fixtures DEPENDS "${client_sound_fixtures}/sound_arch.ini")
  add_executable(native-client-sound-source native_client_sound_source.cpp
    "${PROJECT_SOURCE_DIR}/linux/src/client_startup.cpp")
  target_include_directories(native-client-sound-source PRIVATE "${PROJECT_SOURCE_DIR}/src/include"
    "${PROJECT_SOURCE_DIR}/src/freelancer/Client")
  target_compile_options(native-client-sound-source PRIVATE -fms-extensions -fdeclspec)
  target_link_libraries(native-client-sound-source PRIVATE fl-client-objects Common DALib dacom imeui
    fl-linux-platform fl-client-license fl-client-audio PkgConfig::SDL3)
  target_link_options(native-client-sound-source PRIVATE -Wl,--no-undefined)
  set_target_properties(native-client-sound-source PROPERTIES ENABLE_EXPORTS ON)
  add_dependencies(native-client-sound-source SoundManager SoundStreamer ReadFile native-client-sound-fixtures)
  add_test(NAME native-client-sound-source COMMAND native-client-sound-source
    "${FL_BIN_DIR}" "${client_sound_fixtures}")
  set_tests_properties(native-client-sound-source PROPERTIES TIMEOUT 30)
endif()

if(TARGET fl-client-objects AND TARGET RP8)
  add_executable(native-client-display-mode native_client_display_mode.cpp
    "${PROJECT_SOURCE_DIR}/linux/src/client_startup.cpp")
  target_include_directories(native-client-display-mode PRIVATE "${PROJECT_SOURCE_DIR}/src/include"
    "${PROJECT_SOURCE_DIR}/src/freelancer/Client")
  target_compile_options(native-client-display-mode PRIVATE -fms-extensions -fdeclspec)
  target_link_libraries(native-client-display-mode PRIVATE fl-client-objects Common DALib dacom imeui
    fl-linux-platform fl-client-license fl-client-audio PkgConfig::SDL3)
  target_link_options(native-client-display-mode PRIVATE -Wl,--no-undefined)
  set_target_properties(native-client-display-mode PROPERTIES ENABLE_EXPORTS ON)
  add_dependencies(native-client-display-mode freelancer)
  add_test(NAME native-client-display-mode COMMAND "${FL_XVFB_RUN}" -a
    -s "-screen 0 1600x1080x24 -nolisten tcp"
    "$<TARGET_FILE:native-client-display-mode>" "${FL_BIN_DIR}")
  set_tests_properties(native-client-display-mode PROPERTIES TIMEOUT 45 LABELS "gpu"
    ENVIRONMENT "DXVK_WSI_DRIVER=SDL3;SDL_VIDEODRIVER=x11;SDL_AUDIODRIVER=disk;SDL_AUDIO_DISK_OUTPUT_FILE=${CMAKE_CURRENT_BINARY_DIR}/client-display.raw;DBUS_SESSION_BUS_ADDRESS=unix:path=/dev/null")
endif()

if(TARGET DALib AND TARGET RP8)
  add_executable(native-dalib-missing-renderer native_dalib_missing_renderer.cpp)
  target_include_directories(native-dalib-missing-renderer PRIVATE "${PROJECT_SOURCE_DIR}/src/include")
  target_compile_options(native-dalib-missing-renderer PRIVATE -fms-extensions -fdeclspec)
  target_link_libraries(native-dalib-missing-renderer PRIVATE DALib dacom fl-linux-platform PkgConfig::SDL3)
  add_dependencies(native-dalib-missing-renderer freelancer)
  foreach(scenario missing headless)
    add_test(NAME native-dalib-renderer-${scenario} COMMAND native-dalib-missing-renderer
      "${FL_BIN_DIR}" ${scenario})
    set_tests_properties(native-dalib-renderer-${scenario} PROPERTIES TIMEOUT 20
      ENVIRONMENT "SDL_VIDEODRIVER=dummy")
  endforeach()
endif()

# FSpatialEntry dual-width layout pins + spatial partition behavior
# The layout half builds and runs on both i686 and amd64; the production-
# behavior half links Common and is built on i686 today because compiling
# src/Common/common_spatial.cpp on LP64 is still blocked by the separate
# common_misc.h File/Heap layout family.
add_executable(native-spatial-layout native_spatial_layout.cpp)
target_include_directories(native-spatial-layout PRIVATE "${PROJECT_SOURCE_DIR}/src/include")
target_compile_options(native-spatial-layout PRIVATE -fms-extensions -fdeclspec)
add_test(NAME native-spatial-layout COMMAND native-spatial-layout)

if(TARGET Common AND CMAKE_SIZEOF_VOID_P EQUAL 4)
  add_executable(native-spatial-behavior native_spatial_layout.cpp)
  target_include_directories(native-spatial-behavior PRIVATE "${PROJECT_SOURCE_DIR}/src/include")
  target_compile_options(native-spatial-behavior PRIVATE -fms-extensions -fdeclspec)
  target_compile_definitions(native-spatial-behavior PRIVATE FL_SPATIAL_BEHAVIOR=1)
  target_link_libraries(native-spatial-behavior PRIVATE Common)
  add_test(NAME native-spatial-behavior COMMAND native-spatial-behavior)
endif()

# File and Heap are host-only records. Exercise their exact per-width layout
# and the real production implementations without requiring the rest of Common
# to be ready for LP64 yet.
add_executable(native-file-heap-layout
  native_file_heap_layout.cpp
  "${PROJECT_SOURCE_DIR}/src/Common/common_file.cpp"
  "${PROJECT_SOURCE_DIR}/src/Common/common_heap.cpp")
target_include_directories(native-file-heap-layout PRIVATE
  "${PROJECT_SOURCE_DIR}/src/include"
  "${PROJECT_SOURCE_DIR}/linux/include"
  "${PROJECT_SOURCE_DIR}/src/IVP"
  "${PROJECT_SOURCE_DIR}/src/qhull/vendor")
target_include_directories(native-file-heap-layout SYSTEM PRIVATE
  "${PROJECT_SOURCE_DIR}/third_party/directx-headers")
target_compile_definitions(native-file-heap-layout PRIVATE
  COMMON_EXPORTS DllMain=FlCommonDllMain)
target_compile_options(native-file-heap-layout PRIVATE -fms-extensions -fdeclspec)
add_test(NAME native-file-heap-layout COMMAND native-file-heap-layout)

# TextRenderContext still prevents common_text.h from compiling on amd64.
if(TARGET Common AND CMAKE_SIZEOF_VOID_P EQUAL 4)
  add_executable(native-fmtstr-layout native_fmtstr_layout.cpp)
  target_link_libraries(native-fmtstr-layout PRIVATE Common)
  target_compile_options(native-fmtstr-layout PRIVATE -fms-extensions -fdeclspec)
  add_test(NAME native-fmtstr-layout COMMAND native-fmtstr-layout)
endif()

add_executable(native-ivp-vector native_ivp_vector.cpp)
target_include_directories(native-ivp-vector PRIVATE "${PROJECT_SOURCE_DIR}/src/IVP")
if(TARGET fl-common-objects)
  target_sources(native-ivp-vector PRIVATE "${PROJECT_SOURCE_DIR}/src/IVP/ivp_utility/ivp_u_bigvector.cpp")
  target_compile_definitions(native-ivp-vector PRIVATE FL_TEST_IVP_BIG_VECTOR)
  target_compile_options(native-ivp-vector PRIVATE -fms-extensions)
endif()
add_test(NAME native-ivp-vector COMMAND native-ivp-vector)

if(TARGET freelancer-launcher)
  add_test(NAME native-hd-pack-install COMMAND "${Python3_EXECUTABLE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/hd_pack_install.py")
  set_tests_properties(native-hd-pack-install PROPERTIES TIMEOUT 20)
endif()
