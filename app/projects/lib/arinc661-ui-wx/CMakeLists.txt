cmake_minimum_required(VERSION 3.28)
project(arinc661-ui-wx LANGUAGES C CXX)

# Standalone build (cmake -S projects/lib/arinc661-ui-wx): shared glue (standards,
# cpm engine, Find modules, helpers); libraries through their Find modules.
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    include("${CMAKE_CURRENT_SOURCE_DIR}/../../../build/cmake/bootstrap.cmake")
endif()

find_package(spdlog         REQUIRED)
find_package(wxWidgets      REQUIRED)     # cpm: wxWidgets 3.3.4 -> wx::core wx::base wx::gl wx::propgrid
find_package(arinc661-core  REQUIRED)
find_package(arinc661-net   REQUIRED)
find_package(arinc661-render REQUIRED)

j661_system_headers(spdlog wxcore wxbase wxgl wxpropgrid)

j661_add_library(arinc661_ui_wx ARINC661_UI_WX
    ALIAS arinc661::ui-wx
    include/arinc661/wx/app_support.h
    include/arinc661/wx/export.h
    include/arinc661/wx/frames.h
    include/arinc661/wx/gl_canvas.h
    include/arinc661/wx/panels.h
    include/arinc661/wx/rasterizer.h
    src/app_support.cpp
    src/client_frame.cpp
    src/editor_frame.cpp
    src/frame_base.cpp
    src/gl_canvas.cpp
    src/panels.cpp
    src/rasterizer.cpp
    src/server_frame.cpp)

target_include_directories(arinc661_ui_wx PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(arinc661_ui_wx PUBLIC
    arinc661::core
    arinc661::net
    arinc661::render
    spdlog::spdlog
    wx::core wx::base wx::gl wx::propgrid)
