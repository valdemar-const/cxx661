# Unit tests of arinc661-script (GoogleTest from the cpm pantry).
find_package(GTest REQUIRED)

cxx661_system_headers(gtest gtest_main)

add_executable(arinc661_script_tests script_test.cpp)
cxx661_configure_target(arinc661_script_tests STRICT)
cxx661_link_static_runtime(arinc661_script_tests)
target_link_libraries(arinc661_script_tests PRIVATE arinc661::script GTest::gtest_main)
add_test(NAME arinc661-script COMMAND arinc661_script_tests)
target_compile_definitions(arinc661_script_tests PRIVATE CXX661_APP_DIR="${CXX661_SOURCE_DIR}")
