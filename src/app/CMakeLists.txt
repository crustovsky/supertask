# Everything but main() is a library, so that the model and the window can
# be built into tests as well as into the program.
qt_add_library(supertask_app STATIC
  bench.cpp
  config.cpp
  theme.cpp
  format.cpp
  instance.cpp
  worker.cpp
  helperclient.cpp
  processmodel.cpp
  messagebar.cpp
  navrail.cpp
  processestab.cpp
  graph.cpp
  performancepages.cpp
  performancetab.cpp
  servicebus.cpp
  servicestab.cpp
  mainwindow.cpp
)
target_link_libraries(supertask_app PUBLIC supertask_core Qt6::Widgets Qt6::DBus)

qt_add_executable(supertask main.cpp)
target_compile_definitions(supertask PRIVATE SUPERTASK_VERSION="${PROJECT_VERSION}")
target_link_libraries(supertask PRIVATE supertask_app)
install(TARGETS supertask RUNTIME DESTINATION bin)
