cmake_minimum_required(VERSION 3.28)
project(arinc661-rpc LANGUAGES C CXX)

# Standalone build (cmake -S projects/lib/arinc661-rpc): shared glue (standards,
# cpm engine, Find modules, helpers); dependencies through find_package().
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    include("${CMAKE_CURRENT_SOURCE_DIR}/../../../build/cmake/bootstrap.cmake")
endif()

find_package(Threads        REQUIRED)
find_package(Boost 1.91     REQUIRED)          # cpm: Boost.Asio (header-only) for the HTTP listener
find_package(arinc661-core  REQUIRED)
find_package(arinc661-editor-core REQUIRED)
find_package(arinc661-script REQUIRED)         # eval_script runs the same Lua runtime as the console

cxx661_system_headers(boost_headers boost_asio)

cxx661_add_library(arinc661_rpc ARINC661_RPC
    ALIAS arinc661::rpc
    STRICT
    include/arinc661/rpc/api.h
    include/arinc661/rpc/export.h
    include/arinc661/rpc/jsonrpc.h
    include/arinc661/rpc/server.h
    src/api.cpp
    src/jsonrpc.cpp
    src/server.cpp)

target_include_directories(arinc661_rpc PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(arinc661_rpc PUBLIC
    arinc661::editor-core
    arinc661::script
    Boost::asio
    Threads::Threads)

if(CXX661_BUILD_TESTS AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/CMakeLists.txt")
    add_subdirectory(tests)
endif()
