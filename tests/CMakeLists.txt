qt_add_executable(test_core test_core.cpp)
target_link_libraries(test_core PRIVATE supertask_core Qt6::Test)
target_compile_definitions(test_core PRIVATE FIXTURES="${CMAKE_SOURCE_DIR}/tests/fixtures")
add_test(NAME core COMMAND test_core)

# The tree model under a sequence of snapshots, checked by Qt's model tester.
qt_add_executable(test_model test_model.cpp)
target_link_libraries(test_model PRIVATE supertask_app Qt6::Test)
add_test(NAME model COMMAND test_model)
set_tests_properties(model PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
