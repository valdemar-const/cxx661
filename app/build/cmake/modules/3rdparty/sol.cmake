# sol.cmake — cpm POST hook of the `sol` dependency (deps.toml: download_only + post).
#
# sol2 3.5.0 (https://github.com/ThePhD/sol2, MIT) is header-only. Its own
# CMakeLists.txt looks for (or downloads and builds) a Lua of its own and pulls
# in tests, examples and install rules, so the archive is only downloaded
# (DOWNLOAD_ONLY) and this hook declares the interface target over the headers.
#
# Result of find_package(sol): target sol2::sol2 (SYSTEM include, <sol/sol.hpp>).
include_guard(GLOBAL)

if(TARGET sol2::sol2)
    return()
endif()

if(NOT EXISTS "${sol_SOURCE_DIR}/include/sol/sol.hpp")
    message(FATAL_ERROR "sol.cmake: sol2 headers not found under '${sol_SOURCE_DIR}/include'")
endif()

add_library(sol2 INTERFACE)
add_library(sol2::sol2 ALIAS sol2)
target_include_directories(sol2 SYSTEM INTERFACE "${sol_SOURCE_DIR}/include")
target_compile_features(sol2 INTERFACE cxx_std_20)
# Safety checks of the bindings: usertype errors and boundary violations raise
# a Lua error (collected by the script runner) instead of being undefined behaviour.
target_compile_definitions(sol2 INTERFACE SOL_ALL_SAFETIES_ON SOL_SAFE_USERTYPE SOL_SAFE_FUNCTION_OBJECTS)
