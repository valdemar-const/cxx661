# Unit tests of arinc661-rpc (GoogleTest from the cpm pantry).
find_package(GTest REQUIRED)

j661_system_headers(gtest gtest_main boost_headers boost_asio)

add_executable(arinc661_rpc_tests rpc_test.cpp)
j661_configure_target(arinc661_rpc_tests STRICT)
j661_link_static_runtime(arinc661_rpc_tests)
target_link_libraries(arinc661_rpc_tests PRIVATE arinc661::rpc Boost::asio GTest::gtest_main)
add_test(NAME arinc661-rpc COMMAND arinc661_rpc_tests)
target_compile_definitions(arinc661_rpc_tests PRIVATE J661_APP_DIR="${J661_SOURCE_DIR}")
