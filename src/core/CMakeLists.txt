# core: collectors, snapshot and app grouping. QtCore only, so the root
# helper can link it without a GUI.
qt_add_library(supertask_core STATIC
  procfs.cpp
  sampler.cpp
  system.cpp
  netdiag.cpp
  drm.cpp
  gpu.cpp
  unixsocket.cpp
  hyprland.cpp
  systemdunit.cpp
  services.cpp
  grouping.cpp
  desktop.cpp
  snapshot.cpp
  signal.cpp
  wire.cpp
)
target_link_libraries(supertask_core PUBLIC Qt6::Core)
