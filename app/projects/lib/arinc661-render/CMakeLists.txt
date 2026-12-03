cmake_minimum_required(VERSION 3.28)
project(arinc661-render LANGUAGES C CXX)

# Standalone build (cmake -S projects/lib/arinc661-render): shared glue (standards,
# cpm engine, Find modules, helpers); dependencies through their Find modules.
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    include("${CMAKE_CURRENT_SOURCE_DIR}/../../../build/cmake/bootstrap.cmake")
endif()

find_package(spdlog         REQUIRED)
find_package(glm            REQUIRED)
find_package(arinc661-gl    REQUIRED)
find_package(arinc661-core  REQUIRED)

cxx661_system_headers(spdlog glm glm-header-only)

cxx661_add_library(arinc661_render ARINC661_RENDER
    ALIAS arinc661::render
    STRICT
    include/arinc661/render/export.h
    include/arinc661/render/renderer.h
    src/painter.cpp
    src/painter.h
    src/renderer.cpp
    src/shapes.cpp
    src/shapes.h)

target_include_directories(arinc661_render PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(arinc661_render PUBLIC
    arinc661::core
    arinc661::gl
    glm::glm
    spdlog::spdlog)
