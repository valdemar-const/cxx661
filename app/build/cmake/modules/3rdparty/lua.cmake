# lua.cmake — cpm POST hook of the `lua` dependency (deps.toml: download_only + post).
#
# Lua 5.4.9 comes from the official tarball (https://www.lua.org/ftp/),
# `cpm add lua <url> --version 5.4.9` keeps a copy in the pantry. The archive
# has no CMakeLists.txt, so the cpm engine only downloads it (DOWNLOAD_ONLY)
# and this recipe builds it: one static library with the core and the
# standard libraries (the `lua` / `luac` command line tools are not built).
#
# Result of find_package(lua):
#   target lua::lua            static Lua 5.4 (C API), usage requirements included
#   variable LUA_VERSION_STRING "5.4.9", LUA_INCLUDE_DIR, LUA_LIBRARIES
include_guard(GLOBAL)

if(TARGET lua::lua)
    set(LUA_VERSION_STRING "5.4.9" PARENT_SCOPE)
    return()
endif()

# The tarball (and the pantry archive) hold the sources in a lua-5.4.9/ folder.
set(_lua_src "${lua_SOURCE_DIR}")
if(NOT EXISTS "${_lua_src}/lua.h")
    file(GLOB _lua_nested LIST_DIRECTORIES true "${_lua_src}/lua-*/src/lua.h")
    list(LENGTH _lua_nested _lua_nested_count)
    if(_lua_nested_count GREATER 0)
        get_filename_component(_lua_src "${_lua_nested}" DIRECTORY)
    endif()
endif()
if(NOT EXISTS "${_lua_src}/lua.h")
    message(FATAL_ERROR "lua.cmake: no Lua sources under '${lua_SOURCE_DIR}' (looked for src/lua.h)")
endif()

# os, io and package (require/loadlib) are not built at all: the sandbox of
# the editor never opens them, and without the code they cannot be reached
file(GLOB _lua_sources CONFIGURE_DEPENDS "${_lua_src}/l*.c")
list(FILTER _lua_sources EXCLUDE REGEX "/(lua|luac|loslib|liolib|loadlib)\\.c$")

add_library(lua54 STATIC ${_lua_sources})
add_library(lua::lua ALIAS lua54)
target_include_directories(lua54 PUBLIC "${_lua_src}")
set_target_properties(lua54 PROPERTIES
    OUTPUT_NAME lua54
    ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib"
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
# Lua's sources are plain C89/C99; the build asks for C17 globally which is fine,
# MSVC only needs the secure-CRT silence.
if(MSVC)
    target_compile_definitions(lua54 PRIVATE _CRT_SECURE_NO_WARNINGS)
endif()
if(UNIX AND NOT APPLE)
    # dl and m are needed by the dynamic library loader and the math functions
    target_link_libraries(lua54 PUBLIC ${CMAKE_DL_LIBS} m)
endif()

set(LUA_VERSION_STRING "5.4.9" PARENT_SCOPE)
set(LUA_INCLUDE_DIR "${_lua_src}" PARENT_SCOPE)
set(LUA_LIBRARIES lua::lua PARENT_SCOPE)
unset(_lua_src)
unset(_lua_nested)
unset(_lua_nested_count)
unset(_lua_sources)
