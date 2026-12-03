# Findarinc661-net.cmake — local Find module for the in-repo library projects/lib/arinc661-net.
#
# Subprojects ask for it with a plain
#     find_package(arinc661-net REQUIRED)
# and link against the arinc661::net target. In the root build the target already
# exists; when a subproject is configured standalone the library is pulled in
# with add_subdirectory().
if(TARGET arinc661::net)
    set(arinc661-net_FOUND TRUE)
    return()
endif()

set(_cxx661_dir "${CMAKE_CURRENT_LIST_DIR}/../../../projects/lib/arinc661-net")
if(NOT EXISTS "${_cxx661_dir}/CMakeLists.txt")
    set(arinc661-net_FOUND FALSE)
    if(arinc661-net_FIND_REQUIRED)
        message(FATAL_ERROR "arinc661-net: projects/lib/arinc661-net not found next to this Find module")
    endif()
    return()
endif()

add_subdirectory("${_cxx661_dir}" "${CMAKE_BINARY_DIR}/projects/lib/arinc661-net")
unset(_cxx661_dir)
set(arinc661-net_FOUND TRUE)
