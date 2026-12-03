# Unit tests of arinc661-net (loopback transports, GoogleTest from the cpm pantry).
find_package(GTest REQUIRED)

cxx661_system_headers(gtest gtest_main)

add_executable(arinc661_net_tests net_test.cpp)
cxx661_configure_target(arinc661_net_tests STRICT)
cxx661_link_static_runtime(arinc661_net_tests)
target_link_libraries(arinc661_net_tests PRIVATE arinc661::net GTest::gtest_main)
add_test(NAME arinc661-net COMMAND arinc661_net_tests)
