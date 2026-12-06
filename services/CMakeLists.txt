find_package(PkgConfig REQUIRED)
pkg_check_modules(JGT_SERVICES_SYSTEMD REQUIRED IMPORTED_TARGET libsystemd)

add_library(jgt_services STATIC dbus/connection.cpp dbus/properties.cpp power/power.cpp)
target_include_directories(jgt_services PUBLIC include)
target_link_libraries(jgt_services PUBLIC jgt_core
    PRIVATE jgt_platform_api jgt_platform_os PkgConfig::JGT_SERVICES_SYSTEMD)
jgt_set_warnings(jgt_services)
jgt_enable_sanitizers(jgt_services)

add_subdirectory(audio)
add_subdirectory(launcher)
add_subdirectory(clipboard)

target_sources(jgt_services PRIVATE tray/tray.cpp)
target_sources(jgt_services PRIVATE media/media.cpp)
target_sources(jgt_services PRIVATE notifications/notifications.cpp notifications/model.cpp)
target_sources(jgt_services PRIVATE network/network.cpp bluetooth/bluetooth.cpp)
