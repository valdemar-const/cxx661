# Unit tests of arinc661-script (GoogleTest from the cpm pantry).
find_package(GTest REQUIRED)

j661_system_headers(gtest gtest_main)

add_executable(arinc661_script_tests script_test.cpp)
j661_configure_target(arinc661_script_tests STRICT)
j661_link_static_runtime(arinc661_script_tests)
target_link_libraries(arinc661_script_tests PRIVATE arinc661::script GTest::gtest_main)
add_test(NAME arinc661-script COMMAND arinc661_script_tests)
target_compile_definitions(arinc661_script_tests PRIVATE J661_APP_DIR="${J661_SOURCE_DIR}")
