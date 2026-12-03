cmake_minimum_required(VERSION 3.28)
project(arinc661-net LANGUAGES C CXX)

# Standalone build (cmake -S projects/lib/arinc661-net): shared glue (standards,
# cpm engine, Find modules, helpers) — the core library comes through its own
# Find module, exactly as in the root build.
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    include("${CMAKE_CURRENT_SOURCE_DIR}/../../../build/cmake/bootstrap.cmake")
endif()

find_package(Threads        REQUIRED)
find_package(Boost 1.91     REQUIRED)          # cpm: Boost.Asio (header-only)
find_package(spdlog         REQUIRED)
find_package(arinc661-core  REQUIRED)

cxx661_system_headers(spdlog boost_headers boost_asio)

cxx661_add_library(arinc661_net ARINC661_NET
    ALIAS arinc661::net
    STRICT
    include/arinc661/net/export.h
    include/arinc661/net/transport.h
    src/transport.cpp)

target_include_directories(arinc661_net PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(arinc661_net PUBLIC
    arinc661::core
    Boost::asio
    Threads::Threads
    spdlog::spdlog)

if(CXX661_BUILD_TESTS)
    add_subdirectory(tests)
endif()
