# main.cmake — central build logic of the cxx661 monorepo.
#
# The root CMakeLists.txt includes it right after the toplevel project() call:
#
#     project(cxx661 LANGUAGES C CXX)
#     include(${CMAKE_CURRENT_SOURCE_DIR}/build/cmake/main.cmake)
#
# It pulls in the shared glue (C++23/C17, the cpm 3rdparty engine, the
# Find<Package>.cmake modules) and adds every subproject of the monorepo.
# Each subproject under projects/{lib,bin} is a self-contained CMake project
# that finds its dependencies with plain find_package() calls, so it can also
# be configured on its own (see bootstrap.cmake).
include_guard(GLOBAL)

include("${CMAKE_CURRENT_LIST_DIR}/bootstrap.cmake")

if(CXX661_BUILD_TESTS)
    enable_testing()
endif()

message(STATUS "cxx661: compiler ${CMAKE_CXX_COMPILER_ID} ${CMAKE_CXX_COMPILER_VERSION} (${CMAKE_CXX_COMPILER})")

# ---- libraries: business logic first, drawing and GUI last -----------------
add_subdirectory("${CXX661_SOURCE_DIR}/projects/lib/arinc661-core")   # ARINC 661 model, DF XML, protocol, runtime (GUI-free)
add_subdirectory("${CXX661_SOURCE_DIR}/projects/lib/arinc661-net")    # UA <-> CDS transports (Boost.Asio, GUI-free)
add_subdirectory("${CXX661_SOURCE_DIR}/projects/lib/arinc661-editor-core") # command layer over the opened DF: registry, history, hints, settings (GUI-free)
add_subdirectory("${CXX661_SOURCE_DIR}/projects/lib/arinc661-script")   # Lua 5.4 + sol2: every command as a Lua function in a sandbox (GUI-free)
add_subdirectory("${CXX661_SOURCE_DIR}/projects/lib/arinc661-rpc")    # JSON-RPC 2.0 over HTTP on 127.0.0.1: the local management server (Boost.Asio, GUI-free)
add_subdirectory("${CXX661_SOURCE_DIR}/projects/lib/arinc661-gl")     # reentrant glad (OpenGL 3.3 core, GLAD MX)
add_subdirectory("${CXX661_SOURCE_DIR}/projects/lib/arinc661-render") # OpenGL renderer for layers/widgets
add_subdirectory("${CXX661_SOURCE_DIR}/projects/lib/arinc661-ui-wx")  # wxWidgets windows, panels, canvas host

# ---- programs ---------------------------------------------------------------
add_subdirectory("${CXX661_SOURCE_DIR}/projects/bin/cxx661-server")     # ARINC 661 CDS simulator
add_subdirectory("${CXX661_SOURCE_DIR}/projects/bin/cxx661-client")     # test User Application
add_subdirectory("${CXX661_SOURCE_DIR}/projects/bin/cxx661-editor")     # Definition File editor

# `cmake --build --preset <name> --target cxx661-assets` copies the assets again
cxx661_assets_target()
