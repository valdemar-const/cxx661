# Unit tests of arinc661-core (GoogleTest from the cpm pantry).
find_package(GTest REQUIRED)

cxx661_system_headers(gtest gtest_main)

add_executable(arinc661_core_tests core_test.cpp)
cxx661_configure_target(arinc661_core_tests STRICT)
cxx661_link_static_runtime(arinc661_core_tests)
target_link_libraries(arinc661_core_tests PRIVATE arinc661::core GTest::gtest_main)
add_test(NAME arinc661-core COMMAND arinc661_core_tests)
