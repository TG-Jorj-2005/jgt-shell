# Shader bytes are exposed as jgt::shaders::<symbol>, with the original length.
function(jgt_embed_shader target shader header symbol)
    get_filename_component(shader "${shader}" ABSOLUTE BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
    get_filename_component(header "${header}" ABSOLUTE BASE_DIR "${CMAKE_CURRENT_BINARY_DIR}")
    add_custom_command(
        OUTPUT "${header}"
        COMMAND "${CMAKE_COMMAND}" "-DINPUT=${shader}" "-DOUTPUT=${header}" "-DSYMBOL=${symbol}"
                -P "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/EmbedShader.cmake"
        DEPENDS "${shader}" "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/EmbedShader.cmake"
        VERBATIM
    )
    target_sources(${target} PRIVATE "${header}")
endfunction()

function(jgt_wayland_protocol target xml basename)
    find_program(WAYLAND_SCANNER wayland-scanner REQUIRED)
    get_filename_component(xml "${xml}" ABSOLUTE BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
    set(header "${CMAKE_CURRENT_BINARY_DIR}/${basename}-client-protocol.h")
    set(source "${CMAKE_CURRENT_BINARY_DIR}/${basename}-protocol.c")
    add_custom_command(
        OUTPUT "${header}" "${source}"
        COMMAND "${WAYLAND_SCANNER}" client-header "${xml}" "${header}"
        COMMAND "${WAYLAND_SCANNER}" private-code "${xml}" "${source}"
        DEPENDS "${xml}" "${WAYLAND_SCANNER}"
        VERBATIM
    )
    target_sources(${target} PRIVATE "${header}" "${source}")
    target_include_directories(${target} PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
endfunction()
