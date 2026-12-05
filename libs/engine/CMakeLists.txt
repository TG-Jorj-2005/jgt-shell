find_package(PkgConfig REQUIRED)
find_package(PNG REQUIRED)
find_package(JPEG REQUIRED)
pkg_check_modules(JGT_TEXT REQUIRED IMPORTED_TARGET pangocairo>=1.50 cairo-ft)
pkg_check_modules(JGT_WEBP REQUIRED IMPORTED_TARGET libwebp)

option(JGT_SVG_RSVG "Enable the librsvg and Cairo rasterizer" ON)
option(JGT_SVG_LUNA "Enable the LunaSVG 3 and PlutoVG rasterizer" OFF)

add_library(jgt_engine STATIC
    src/animation.cpp
    src/image_decoder.cpp
    src/raster_codecs.c
    src/scene.cpp
    src/svg_rasterizer.cpp
    src/text.cpp
    src/texture_cache.cpp
    src/widgets.cpp
)
target_include_directories(jgt_engine PUBLIC include)
target_link_libraries(jgt_engine PUBLIC jgt_core jgt_platform_os
    PRIVATE PkgConfig::JGT_TEXT PNG::PNG JPEG::JPEG PkgConfig::JGT_WEBP)
if(JGT_SVG_RSVG OR JGT_SVG_LUNA OR JGT_BUILD_SVG_SPIKE)
    pkg_check_modules(JGT_SVG_XML REQUIRED IMPORTED_TARGET libxml-2.0)
    target_link_libraries(jgt_engine PRIVATE PkgConfig::JGT_SVG_XML)
endif()
if(JGT_SVG_RSVG OR JGT_BUILD_SVG_SPIKE)
    pkg_check_modules(JGT_RSVG REQUIRED IMPORTED_TARGET librsvg-2.0>=2.46 cairo)
    target_link_libraries(jgt_engine PRIVATE PkgConfig::JGT_RSVG)
    target_compile_definitions(jgt_engine PRIVATE JGT_SVG_RSVG)
endif()
if(JGT_SVG_LUNA OR JGT_BUILD_SVG_SPIKE)
    pkg_check_modules(JGT_LUNA REQUIRED IMPORTED_TARGET lunasvg>=3.0 lunasvg<4 plutovg)
    target_link_libraries(jgt_engine PRIVATE PkgConfig::JGT_LUNA)
    target_compile_definitions(jgt_engine PRIVATE JGT_SVG_LUNA)
endif()
jgt_set_warnings(jgt_engine)
jgt_enable_sanitizers(jgt_engine)
