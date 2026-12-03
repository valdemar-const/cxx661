cmake_minimum_required(VERSION 3.28)
project(arinc661-script LANGUAGES C CXX)

# Standalone build (cmake -S projects/lib/arinc661-script): shared glue
# (standards, cpm engine, Find modules, helpers); dependencies through find_package.
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    include("${CMAKE_CURRENT_SOURCE_DIR}/../../../build/cmake/bootstrap.cmake")
endif()

# Lua 5.4.9: the official tarball (cpm pantry), built by the recipe lua.cmake -> lua::lua
# sol2 3.5.0: header-only bindings (MIT) -> sol2::sol2
find_package(Threads        REQUIRED)
find_package(lua            REQUIRED)
find_package(sol            REQUIRED)
find_package(arinc661-core  REQUIRED)
find_package(arinc661-editor-core REQUIRED)

cxx661_system_headers(sol2)

# sol2 templates are heavy: one translation unit includes them (runtime.cpp).
cxx661_add_library(arinc661_script ARINC661_SCRIPT
    ALIAS arinc661::script
    include/arinc661/script/export.h
    include/arinc661/script/runtime.h
    src/runtime.cpp)

target_include_directories(arinc661_script PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(arinc661_script PUBLIC
    arinc661::editor-core
    sol2::sol2
    lua::lua
    Threads::Threads)

if(CXX661_BUILD_TESTS AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/CMakeLists.txt")
    add_subdirectory(tests)
endif()
