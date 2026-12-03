cmake_minimum_required(VERSION 3.28)
project(arinc661-editor-core LANGUAGES C CXX)

# Standalone build (cmake -S projects/lib/arinc661-editor-core): shared glue
# (standards, cpm engine, Find modules, helpers); dependencies through find_package.
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    include("${CMAKE_CURRENT_SOURCE_DIR}/../../../build/cmake/bootstrap.cmake")
endif()

find_package(spdlog         REQUIRED)
find_package(nlohmann_json  REQUIRED)     # cpm: JSON values of the command layer
find_package(rapidfuzz      REQUIRED)     # cpm: "did you mean" hints
find_package(arinc661-core  REQUIRED)

cxx661_system_headers(spdlog nlohmann_json rapidfuzz)

cxx661_add_library(arinc661_editor_core ARINC661_EDITOR
    ALIAS arinc661::editor-core
    STRICT
    include/arinc661/editor/commands.h
    include/arinc661/editor/dispatch.h
    include/arinc661/editor/document.h
    include/arinc661/editor/editor.h
    include/arinc661/editor/export.h
    include/arinc661/editor/history.h
    include/arinc661/editor/settings.h
    include/arinc661/editor/suggest.h
    include/arinc661/editor/value.h
    src/builtin_commands.cpp
    src/builtin_help.cpp
    src/builtin_widgets.cpp
    src/commands.cpp
    src/document.cpp
    src/history.cpp
    src/settings.cpp
    src/suggest.cpp
    src/value.cpp)

target_include_directories(arinc661_editor_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(arinc661_editor_core PUBLIC
    arinc661::core
    nlohmann_json::nlohmann_json
    rapidfuzz::rapidfuzz
    spdlog::spdlog)

if(CXX661_BUILD_TESTS AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/CMakeLists.txt")
    add_subdirectory(tests)
endif()
