cmake_minimum_required(VERSION 3.28)
project(cxx661-client LANGUAGES C CXX)

# Standalone build (cmake -S projects/bin/cxx661-client): shared glue + libraries through find_package().
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    include("${CMAKE_CURRENT_SOURCE_DIR}/../../../build/cmake/bootstrap.cmake")
endif()

find_package(spdlog         REQUIRED)
find_package(wxWidgets      REQUIRED)
find_package(arinc661-core  REQUIRED)
find_package(arinc661-ui-wx REQUIRED)

cxx661_add_executable(cxx661-client src/main.cpp)

target_link_libraries(cxx661-client PRIVATE arinc661::ui-wx spdlog::spdlog)
