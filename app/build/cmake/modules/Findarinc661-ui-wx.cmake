# Findarinc661-ui-wx.cmake — local Find module for the in-repo library projects/lib/arinc661-ui-wx.
#
# Subprojects ask for it with a plain
#     find_package(arinc661-ui-wx REQUIRED)
# and link against the arinc661::ui-wx target. In the root build the target already
# exists; when a subproject is configured standalone the library is pulled in
# with add_subdirectory().
if(TARGET arinc661::ui-wx)
    set(arinc661-ui-wx_FOUND TRUE)
    return()
endif()

set(_cxx661_dir "${CMAKE_CURRENT_LIST_DIR}/../../../projects/lib/arinc661-ui-wx")
if(NOT EXISTS "${_cxx661_dir}/CMakeLists.txt")
    set(arinc661-ui-wx_FOUND FALSE)
    if(arinc661-ui-wx_FIND_REQUIRED)
        message(FATAL_ERROR "arinc661-ui-wx: projects/lib/arinc661-ui-wx not found next to this Find module")
    endif()
    return()
endif()

add_subdirectory("${_cxx661_dir}" "${CMAKE_BINARY_DIR}/projects/lib/arinc661-ui-wx")
unset(_cxx661_dir)
set(arinc661-ui-wx_FOUND TRUE)
