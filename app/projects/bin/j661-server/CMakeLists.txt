cmake_minimum_required(VERSION 3.28)
project(j661-server LANGUAGES C CXX)

# Standalone build (cmake -S projects/bin/j661-server): shared glue + libraries through find_package().
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    include("${CMAKE_CURRENT_SOURCE_DIR}/../../../build/cmake/bootstrap.cmake")
endif()

find_package(spdlog         REQUIRED)
find_package(wxWidgets      REQUIRED)
find_package(arinc661-core  REQUIRED)
find_package(arinc661-ui-wx REQUIRED)

j661_add_executable(j661-server src/main.cpp)

target_link_libraries(j661-server PRIVATE arinc661::ui-wx spdlog::spdlog)
