# Generate resource-only PE containers from the original project RC sources.
# These files are read as data by fl-pe-resources; they are never executed.
find_program(FL_LLVM_RC NAMES llvm-rc-19 llvm-rc REQUIRED)
find_program(FL_LLD_LINK NAMES lld-link-19 lld-link REQUIRED)
find_path(FL_RC_SDK_HEADERS windows.h PATHS /usr/share/mingw-w64/include
  /usr/i686-w64-mingw32/include NO_DEFAULT_PATH REQUIRED)
function(fl_resource_data name)
  if(ARGC GREATER 1)
    set(rc "${ARGV1}")
    get_filename_component(resource_dir "${rc}" DIRECTORY)
  else()
    set(resource_dir "${PROJECT_SOURCE_DIR}/src/Resources/${name}")
    set(rc "${resource_dir}/${name}.rc")
  endif()
  set(codepage 65001)
  if(ARGC GREATER 2)
    set(codepage "${ARGV2}")
  endif()
  file(GLOB payloads CONFIGURE_DEPENDS "${resource_dir}/*.txt"
    "${resource_dir}/*.ico" "${resource_dir}/*.cur" "${resource_dir}/*.bmp")
  set(output "${FL_BIN_DIR}/${name}.dll")
  set(res "${CMAKE_CURRENT_BINARY_DIR}/resources/${name}.res")
  add_custom_command(OUTPUT "${output}"
    COMMAND "${CMAKE_COMMAND}" -E make_directory
      "${CMAKE_CURRENT_BINARY_DIR}/resources" "${FL_BIN_DIR}"
    # Some reconstructed dialogs use bare standard class identifiers. Expand
    # them to the same Win32 class names, without rewriting or dropping RC.
    COMMAND "${FL_LLVM_RC}" /c "${codepage}" /D "BUTTON=\"Button\""
      /D "STATIC=\"Static\"" /D "EDIT=\"Edit\""
      /D "LISTBOX=\"ListBox\"" /D "COMBOBOX=\"ComboBox\""
      /D "SCROLLBAR=\"ScrollBar\"" /I "${FL_RC_SDK_HEADERS}" /fo "${res}" "${rc}"
    COMMAND "${FL_LLD_LINK}" /dll /noentry /machine:x86 /timestamp:0
      "/out:${output}" "${res}"
    DEPENDS "${rc}" ${payloads} WORKING_DIRECTORY "${resource_dir}" VERBATIM)
  add_custom_target(resource-data-${name} DEPENDS "${output}")
  add_dependencies(fl-resource-data resource-data-${name})
endfunction()
add_custom_target(fl-resource-data ALL)
foreach(name resources NameResources InfoCards MiscText MiscTextInfo2
    EquipResources OfferBribeResources serverresources)
  fl_resource_data(${name})
endforeach()

fl_resource_data(imeui-data "${PROJECT_SOURCE_DIR}/src/imeui/imeui.rc" 1252)
