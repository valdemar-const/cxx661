# Findarinc661-render.cmake — local Find module for the in-repo library projects/lib/arinc661-render.
#
# Subprojects ask for it with a plain
#     find_package(arinc661-render REQUIRED)
# and link against the arinc661::render target. In the root build the target already
# exists; when a subproject is configured standalone the library is pulled in
# with add_subdirectory().
if(TARGET arinc661::render)
    set(arinc661-render_FOUND TRUE)
    return()
endif()

set(_cxx661_dir "${CMAKE_CURRENT_LIST_DIR}/../../../projects/lib/arinc661-render")
if(NOT EXISTS "${_cxx661_dir}/CMakeLists.txt")
    set(arinc661-render_FOUND FALSE)
    if(arinc661-render_FIND_REQUIRED)
        message(FATAL_ERROR "arinc661-render: projects/lib/arinc661-render not found next to this Find module")
    endif()
    return()
endif()

add_subdirectory("${_cxx661_dir}" "${CMAKE_BINARY_DIR}/projects/lib/arinc661-render")
unset(_cxx661_dir)
set(arinc661-render_FOUND TRUE)
