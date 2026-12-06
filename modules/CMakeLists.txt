add_library(jgt_desktop monitor_key.cpp views.cpp)
target_sources(jgt_desktop PRIVATE control_center.cpp media_widget.cpp volume_osd.cpp) # T6b surfaces
target_link_libraries(jgt_desktop PUBLIC jgt_services jgt_services_audio)
target_include_directories(jgt_desktop PUBLIC include)
target_link_libraries(jgt_desktop PUBLIC jgt_core jgt_engine jgt_theme jgt_platform_api jgt_config jgt_extensions)
jgt_set_warnings(jgt_desktop)
jgt_enable_sanitizers(jgt_desktop)

# T6c desktop surfaces
target_sources(jgt_desktop PRIVATE dock_visibility.cpp notification_views.cpp wallpaper_gallery.cpp launcher_view.cpp list_panel.cpp)
target_link_libraries(jgt_desktop PUBLIC jgt_services PRIVATE jgt_platform_os)
