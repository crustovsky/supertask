cmake_minimum_required(VERSION 3.28)
project(supertask VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

# A package builds what it ships. Development and CI turn SUPERTASK_WERROR on.
option(BUILD_TESTING "Build the tests (needs Qt Test)" ON)
option(SUPERTASK_WERROR "Treat compiler warnings as errors" OFF)

# QtDBus costs nothing at start: the Wayland platform plugin loads it anyway
# (seen in /proc/<pid>/maps of a build that did not link it).
find_package(Qt6 6.10 REQUIRED COMPONENTS Core Gui Widgets DBus)
qt_standard_project_setup()

add_compile_options(-Wall -Wextra -Wpedantic)
if(SUPERTASK_WERROR)
  add_compile_options(-Werror)
endif()
include_directories(${CMAKE_SOURCE_DIR}/src)

add_subdirectory(src/core)
add_subdirectory(src/app)
add_subdirectory(src/helper)

# The helper's path is fixed: the polkit policy names it, and so does the
# window. A prefix other than /usr needs both changed.
install(FILES data/io.github.crustovsky.supertask.policy DESTINATION share/polkit-1/actions)
install(FILES data/supertask.desktop DESTINATION share/applications)
# The icon is for launchers and the compositor, which find it through the
# desktop entry. The app itself never loads it: an icon theme lookup before
# the first frame would cost more than the frame.
foreach(size 16 22 24 32 48 64 128 256)
  install(FILES data/icons/hicolor/${size}x${size}/apps/supertask.png
          DESTINATION share/icons/hicolor/${size}x${size}/apps)
endforeach()
install(FILES data/icons/hicolor/scalable/apps/supertask.svg DESTINATION share/icons/hicolor/scalable/apps)

if(BUILD_TESTING)
  find_package(Qt6 6.10 REQUIRED COMPONENTS Test)
  enable_testing()
  add_subdirectory(tests)
endif()
