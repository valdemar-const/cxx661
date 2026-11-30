cmake_minimum_required(VERSION 3.28)
project(arinc661-gl LANGUAGES C CXX)

# Standalone build: shared glue (standards, cpm engine, Find modules, helpers).
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    include("${CMAKE_CURRENT_SOURCE_DIR}/../../../build/cmake/bootstrap.cmake")
endif()

# glad 2.0.8 (generator) comes from the cpm pantry. The loader sources are
# generated at build time with the MX option: every GL function pointer is a
# member of the GladGLContext structure instead of a global, so several
# contexts/windows can use the loader concurrently (reentrant).
find_package(glad REQUIRED)

glad_add_library(arinc661_glad STATIC
    REPRODUCIBLE              # use the gl.xml bundled with glad, no network
    MX                        # GladGLContext structure, gladLoadGLContext()
    API gl:core=3.3           # OpenGL 3.3 Core profile
    EXTENSIONS GL_KHR_debug)  # only extension: KHR_debug for error messages

add_library(arinc661::gl ALIAS arinc661_glad)
set_target_properties(arinc661_glad PROPERTIES
    ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib"
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
