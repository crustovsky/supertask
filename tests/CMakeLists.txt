qt_add_executable(test_core test_core.cpp)
target_link_libraries(test_core PRIVATE supertask_core Qt6::Test)
target_compile_definitions(test_core PRIVATE FIXTURES="${CMAKE_SOURCE_DIR}/tests/fixtures")
add_test(NAME core COMMAND test_core)

