# Convert only the existing source document, never load its former retail DLL.
find_program(FL_UNRTF_EXECUTABLE NAMES unrtf REQUIRED)
find_program(FL_ZENITY_EXECUTABLE NAMES zenity REQUIRED)
set(FL_LICENSE_TEXT "${CMAKE_BINARY_DIR}/EULA.txt")
add_custom_command(OUTPUT "${FL_LICENSE_TEXT}"
  COMMAND "${Python3_EXECUTABLE}"
    "${PROJECT_SOURCE_DIR}/linux/tools/generate_eula_text.py"
    --input "${PROJECT_SOURCE_DIR}/EULA.RTF" --output "${FL_LICENSE_TEXT}"
    --unrtf "${FL_UNRTF_EXECUTABLE}"
  DEPENDS "${PROJECT_SOURCE_DIR}/EULA.RTF"
    "${PROJECT_SOURCE_DIR}/linux/tools/generate_eula_text.py"
  VERBATIM)
add_custom_target(native-license-data ALL DEPENDS "${FL_LICENSE_TEXT}")
add_library(fl-client-license STATIC src/client_license.cpp)
target_include_directories(fl-client-license PRIVATE "${PROJECT_SOURCE_DIR}/src/include")
target_compile_options(fl-client-license PRIVATE -fms-extensions -fdeclspec)
target_compile_definitions(fl-client-license PRIVATE
  "FL_ZENITY_EXECUTABLE=\"${FL_ZENITY_EXECUTABLE}\"")
target_link_libraries(fl-client-license PUBLIC DALib fl-linux-platform)
set_target_properties(fl-client-license PROPERTIES POSITION_INDEPENDENT_CODE ON)
add_dependencies(fl-client-license native-license-data)
