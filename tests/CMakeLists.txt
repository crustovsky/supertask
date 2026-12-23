qt_add_executable(test_core test_core.cpp)
target_link_libraries(test_core PRIVATE supertask_core Qt6::Test)
target_compile_definitions(test_core PRIVATE FIXTURES="${CMAKE_SOURCE_DIR}/tests/fixtures")
add_test(NAME core COMMAND test_core)

# The machine's collectors: system, sockets, GPU and NPU.
qt_add_executable(test_devices test_devices.cpp)
target_link_libraries(test_devices PRIVATE supertask_core Qt6::Test)
target_compile_definitions(test_devices PRIVATE FIXTURES="${CMAKE_SOURCE_DIR}/tests/fixtures")
add_test(NAME devices COMMAND test_devices)

# The tree model under a sequence of snapshots, checked by Qt's model tester.
qt_add_executable(test_model test_model.cpp)
target_link_libraries(test_model PRIVATE supertask_app Qt6::Test)
add_test(NAME model COMMAND test_model)
set_tests_properties(model PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

# The window itself, without a display: the Performance tab over fixture
# samples, and End task from the button down to a real child process.
qt_add_executable(test_window test_window.cpp)
target_link_libraries(test_window PRIVATE supertask_app Qt6::Test)
target_compile_definitions(test_window PRIVATE FIXTURES="${CMAKE_SOURCE_DIR}/tests/fixtures"
  HELPER="$<TARGET_FILE:supertask-helper>")
add_dependencies(test_window supertask-helper)
add_test(NAME window COMMAND test_window)
set_tests_properties(window PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
