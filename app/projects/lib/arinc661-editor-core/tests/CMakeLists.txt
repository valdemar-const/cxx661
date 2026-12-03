# Unit tests of arinc661-editor-core (GoogleTest from the cpm pantry).
find_package(GTest REQUIRED)

cxx661_system_headers(gtest gtest_main)

add_executable(arinc661_editor_core_tests editor_core_test.cpp)
cxx661_configure_target(arinc661_editor_core_tests STRICT)
cxx661_link_static_runtime(arinc661_editor_core_tests)
target_link_libraries(arinc661_editor_core_tests PRIVATE arinc661::editor-core GTest::gtest_main)
target_compile_definitions(arinc661_editor_core_tests PRIVATE CXX661_APP_DIR="${CXX661_SOURCE_DIR}")
add_test(NAME arinc661-editor-core COMMAND arinc661_editor_core_tests)
