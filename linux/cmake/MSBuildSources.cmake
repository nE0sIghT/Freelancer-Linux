# Retain the actual project's source and static-initialization order. Windows
# compiler flags and binary dependencies remain separate from native targets.
function(fl_msbuild_sources output project)
  find_package(Python3 COMPONENTS Interpreter REQUIRED)
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${project}")
  execute_process(
    COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/linux/tools/msbuild_sources.py" "${project}"
    OUTPUT_VARIABLE inventory OUTPUT_STRIP_TRAILING_WHITESPACE
    COMMAND_ERROR_IS_FATAL ANY)
  string(JSON count LENGTH "${inventory}")
  if(count EQUAL 0)
    message(FATAL_ERROR "No compile sources in ${project}")
  endif()
  math(EXPR last "${count} - 1")
  set(sources)
  foreach(index RANGE 0 ${last})
    string(JSON source GET "${inventory}" ${index})
    list(APPEND sources "${source}")
  endforeach()
  set(${output} "${sources}" PARENT_SCOPE)
endfunction()
