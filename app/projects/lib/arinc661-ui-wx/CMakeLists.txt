cmake_minimum_required(VERSION 3.28)
project(arinc661-ui-wx LANGUAGES C CXX)

# Standalone build (cmake -S projects/lib/arinc661-ui-wx): shared glue (standards,
# cpm engine, Find modules, helpers); libraries through their Find modules.
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    include("${CMAKE_CURRENT_SOURCE_DIR}/../../../build/cmake/bootstrap.cmake")
endif()

find_package(spdlog         REQUIRED)
find_package(wxWidgets      REQUIRED)     # cpm: wxWidgets 3.3.4 -> wx::core wx::base wx::gl wx::aui wx::adv wx::propgrid
if(UNIX AND NOT APPLE)
    # off-screen pictures of the windows (screenshot option): GTK 3 / cairo
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(GTK3 REQUIRED IMPORTED_TARGET gtk+-3.0)
endif()
find_package(arinc661-core  REQUIRED)
find_package(arinc661-net   REQUIRED)
find_package(arinc661-render REQUIRED)
find_package(arinc661-editor-core REQUIRED)   # the command layer, the history, the settings (editor)
find_package(arinc661-script REQUIRED)        # Lua console of the editor
find_package(arinc661-rpc    REQUIRED)        # local management server of the editor

cxx661_system_headers(spdlog wxcore wxbase wxgl wxaui wxadv wxpropgrid)
if(TARGET PkgConfig::GTK3)
    cxx661_system_headers(PkgConfig::GTK3)
endif()

cxx661_add_library(arinc661_ui_wx ARINC661_UI_WX
    ALIAS arinc661::ui-wx
    include/arinc661/wx/api_panels.h
    include/arinc661/wx/app_support.h
    include/arinc661/wx/export.h
    include/arinc661/wx/frames.h
    include/arinc661/wx/gl_canvas.h
    include/arinc661/wx/icons.h
    include/arinc661/wx/panels.h
    include/arinc661/wx/rasterizer.h
    include/arinc661/wx/theme.h
    src/api_panels.cpp
    src/app_support.cpp
    src/client_frame.cpp
    src/editor_frame.cpp
    src/gl_canvas.cpp
    src/icons.cpp
    src/offscreen_capture.cpp
    src/panels.cpp
    src/rasterizer.cpp
    src/server_frame.cpp
    src/theme.cpp)

target_include_directories(arinc661_ui_wx PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(arinc661_ui_wx PUBLIC
    arinc661::core
    arinc661::net
    arinc661::render
    arinc661::editor-core
    arinc661::script
    arinc661::rpc
    spdlog::spdlog
    wx::core wx::base wx::gl wx::aui wx::adv wx::propgrid)
if(TARGET PkgConfig::GTK3)
    target_link_libraries(arinc661_ui_wx PRIVATE PkgConfig::GTK3)
endif()
