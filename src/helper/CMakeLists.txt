# The root helper: core and a request loop. No GUI library is linked into
# what runs as root.
qt_add_executable(supertask-helper main.cpp)
target_link_libraries(supertask-helper PRIVATE supertask_core)
install(TARGETS supertask-helper RUNTIME DESTINATION lib/supertask)
# Nothing that runs as root looks for its libraries relative to itself.
set_target_properties(supertask-helper PROPERTIES INSTALL_RPATH "" SKIP_BUILD_RPATH ON)
