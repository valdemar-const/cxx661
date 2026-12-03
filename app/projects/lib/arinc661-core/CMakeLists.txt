cmake_minimum_required(VERSION 3.28)
project(arinc661-core LANGUAGES C CXX)

# Standalone build (cmake -S projects/lib/arinc661-core): bring in the shared
# glue the root project uses — standards, cpm engine, Find modules, helpers.
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    include("${CMAKE_CURRENT_SOURCE_DIR}/../../../build/cmake/bootstrap.cmake")
endif()

find_package(spdlog       REQUIRED)
find_package(pugixml      REQUIRED)
find_package(tomlplusplus REQUIRED)

cxx661_system_headers(spdlog pugixml tomlplusplus)

cxx661_add_library(arinc661_core ARINC661_CORE
    ALIAS arinc661::core
    STRICT
    include/arinc661/core/catalog_data.h
    include/arinc661/core/config.h
    include/arinc661/core/definition_loader.h
    include/arinc661/core/export.h
    include/arinc661/core/graphics.h
    include/arinc661/core/logging.h
    include/arinc661/core/model.h
    include/arinc661/core/protocol.h
    include/arinc661/core/runtime.h
    include/arinc661/core/types.h
    include/arinc661/core/widget_catalog.h
    src/catalog_data.cpp
    src/config.cpp
    src/definition_loader.cpp
    src/graphics.cpp
    src/logging.cpp
    src/model.cpp
    src/protocol.cpp
    src/runtime.cpp
    src/types.cpp
    src/widget_catalog.cpp)

target_include_directories(arinc661_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(arinc661_core PUBLIC
    spdlog::spdlog
    pugixml::pugixml
    tomlplusplus::tomlplusplus)

if(CXX661_BUILD_TESTS)
    add_subdirectory(tests)
endif()
