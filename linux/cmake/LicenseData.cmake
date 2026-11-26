find_program(FL_ZENITY_EXECUTABLE NAMES zenity REQUIRED)
add_library(fl-client-license STATIC src/client_license.cpp)
target_include_directories(fl-client-license PRIVATE "${PROJECT_SOURCE_DIR}/src/include")
target_compile_options(fl-client-license PRIVATE -fms-extensions -fdeclspec)
target_compile_definitions(fl-client-license PRIVATE
  "FL_ZENITY_EXECUTABLE=\"${FL_ZENITY_EXECUTABLE}\"")
target_link_libraries(fl-client-license PUBLIC DALib fl-linux-platform)
set_target_properties(fl-client-license PROPERTIES POSITION_INDEPENDENT_CODE ON)
