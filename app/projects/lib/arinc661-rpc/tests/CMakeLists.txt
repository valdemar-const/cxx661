# Unit tests of arinc661-rpc (GoogleTest from the cpm pantry).
find_package(GTest REQUIRED)

cxx661_system_headers(gtest gtest_main boost_headers boost_asio)

add_executable(arinc661_rpc_tests rpc_test.cpp)
cxx661_configure_target(arinc661_rpc_tests STRICT)
cxx661_link_static_runtime(arinc661_rpc_tests)
target_link_libraries(arinc661_rpc_tests PRIVATE arinc661::rpc Boost::asio GTest::gtest_main)
add_test(NAME arinc661-rpc COMMAND arinc661_rpc_tests)
target_compile_definitions(arinc661_rpc_tests PRIVATE CXX661_APP_DIR="${CXX661_SOURCE_DIR}")
