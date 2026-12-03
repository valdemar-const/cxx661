# Findarinc661-editor-core.cmake — local Find module for the in-repo library
# projects/lib/arinc661-editor-core.
#
# Subprojects ask for it with a plain
#     find_package(arinc661-editor-core REQUIRED)
# and link against the arinc661::editor-core target. In the root build the
# target already exists; when a subproject is configured standalone the library
# is pulled in with add_subdirectory().
if(TARGET arinc661::editor-core)
    set(arinc661-editor-core_FOUND TRUE)
    return()
endif()

set(_cxx661_dir "${CMAKE_CURRENT_LIST_DIR}/../../../projects/lib/arinc661-editor-core")
if(NOT EXISTS "${_cxx661_dir}/CMakeLists.txt")
    set(arinc661-editor-core_FOUND FALSE)
    if(arinc661-editor-core_FIND_REQUIRED)
        message(FATAL_ERROR "arinc661-editor-core: projects/lib/arinc661-editor-core not found next to this Find module")
    endif()
    return()
endif()

add_subdirectory("${_cxx661_dir}" "${CMAKE_BINARY_DIR}/projects/lib/arinc661-editor-core")
unset(_cxx661_dir)
set(arinc661-editor-core_FOUND TRUE)
