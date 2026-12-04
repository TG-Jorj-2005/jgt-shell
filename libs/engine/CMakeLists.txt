find_package(PkgConfig REQUIRED)
pkg_check_modules(JGT_TEXT REQUIRED IMPORTED_TARGET pangocairo>=1.50 cairo-ft)

add_library(jgt_engine STATIC
    src/animation.cpp
    src/scene.cpp
    src/text.cpp
    src/widgets.cpp
)
target_include_directories(jgt_engine PUBLIC include)
target_link_libraries(jgt_engine PUBLIC jgt_core PRIVATE PkgConfig::JGT_TEXT)
jgt_set_warnings(jgt_engine)
jgt_enable_sanitizers(jgt_engine)
