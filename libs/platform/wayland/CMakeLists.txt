find_package(PkgConfig REQUIRED)
pkg_check_modules(WAYLAND REQUIRED IMPORTED_TARGET wayland-client wayland-egl xkbcommon)
pkg_get_variable(WAYLAND_PROTOCOL_DIR wayland-protocols pkgdatadir)
if(NOT WAYLAND_PROTOCOL_DIR)
    set(WAYLAND_PROTOCOL_DIR /usr/share/wayland-protocols)
endif()

add_library(jgt_platform_wayland STATIC
    src/clipboard.cpp
    src/display.cpp
    src/seat.cpp
    src/surface.cpp
)
target_include_directories(jgt_platform_wayland PUBLIC include)
target_link_libraries(jgt_platform_wayland PUBLIC jgt_core jgt_platform_api jgt_platform_os
    PRIVATE PkgConfig::WAYLAND jgt_diagnostics)
jgt_set_warnings(jgt_platform_wayland)
jgt_enable_sanitizers(jgt_platform_wayland)

foreach(protocol IN ITEMS xdg-shell viewporter presentation-time)
    jgt_wayland_protocol(jgt_platform_wayland
        "${WAYLAND_PROTOCOL_DIR}/stable/${protocol}/${protocol}.xml" "${protocol}")
endforeach()
jgt_wayland_protocol(jgt_platform_wayland
    "${WAYLAND_PROTOCOL_DIR}/staging/ext-data-control/ext-data-control-v1.xml" ext-data-control)
set(linux_dmabuf "${WAYLAND_PROTOCOL_DIR}/stable/linux-dmabuf/linux-dmabuf-v1.xml")
if(NOT EXISTS "${linux_dmabuf}")
    set(linux_dmabuf "${WAYLAND_PROTOCOL_DIR}/unstable/linux-dmabuf/linux-dmabuf-unstable-v1.xml")
endif()
jgt_wayland_protocol(jgt_platform_wayland "${linux_dmabuf}" linux-dmabuf)
foreach(protocol IN ITEMS fractional-scale cursor-shape single-pixel-buffer)
    jgt_wayland_protocol(jgt_platform_wayland
        "${WAYLAND_PROTOCOL_DIR}/staging/${protocol}/${protocol}-v1.xml" "${protocol}")
endforeach()
set(tablet "${WAYLAND_PROTOCOL_DIR}/stable/tablet/tablet-v2.xml")
if(NOT EXISTS "${tablet}")
    set(tablet "${WAYLAND_PROTOCOL_DIR}/unstable/tablet/tablet-unstable-v2.xml")
endif()
jgt_wayland_protocol(jgt_platform_wayland "${tablet}" tablet)
# The wire argument name is immaterial, but "namespace" is reserved in C++.
set(layer_shell "${PROJECT_SOURCE_DIR}/protocols/wlr-layer-shell-unstable-v1.xml")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${layer_shell}")
file(READ "${layer_shell}" layer_shell_xml)
string(REPLACE [=[name="namespace"]=] [=[name="role_namespace"]=] layer_shell_xml "${layer_shell_xml}")
file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/layer-shell.xml" CONTENT "${layer_shell_xml}" @ONLY)
jgt_wayland_protocol(jgt_platform_wayland "${CMAKE_CURRENT_BINARY_DIR}/layer-shell.xml" wlr-layer-shell)
