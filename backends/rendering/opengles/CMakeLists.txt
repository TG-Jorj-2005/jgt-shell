find_package(PkgConfig REQUIRED)
pkg_check_modules(JGT_RENDER_GL REQUIRED IMPORTED_TARGET egl glesv2)

add_library(jgt_render_gles STATIC src/batch.cpp src/renderer.cpp)
target_include_directories(jgt_render_gles PUBLIC include PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
target_link_libraries(jgt_render_gles PUBLIC jgt_engine jgt_core
    PRIVATE jgt_platform_wayland PkgConfig::JGT_RENDER_GL)
jgt_set_warnings(jgt_render_gles)
jgt_enable_sanitizers(jgt_render_gles)

jgt_embed_shader(jgt_render_gles "${PROJECT_SOURCE_DIR}/shaders/quad.vert.glsl" quad_vert.hpp quadVert)
jgt_embed_shader(jgt_render_gles "${PROJECT_SOURCE_DIR}/shaders/quad.frag.glsl" quad_frag.hpp quadFrag)
