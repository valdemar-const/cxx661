# Unit tests of arinc661-editor-core (GoogleTest from the cpm pantry).
find_package(GTest REQUIRED)

j661_system_headers(gtest gtest_main)

add_executable(arinc661_editor_core_tests editor_core_test.cpp)
j661_configure_target(arinc661_editor_core_tests STRICT)
j661_link_static_runtime(arinc661_editor_core_tests)
target_link_libraries(arinc661_editor_core_tests PRIVATE arinc661::editor-core GTest::gtest_main)
target_compile_definitions(arinc661_editor_core_tests PRIVATE J661_APP_DIR="${J661_SOURCE_DIR}")
add_test(NAME arinc661-editor-core COMMAND arinc661_editor_core_tests)
