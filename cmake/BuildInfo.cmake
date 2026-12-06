set(revision unknown)
set(description unknown)
set(dirty false)

# Source archives can build without Git. A checkout must report its actual state.
if(EXISTS "${SOURCE_DIR}/.git")
    if(NOT GIT_EXECUTABLE)
        message(FATAL_ERROR "Git is required to identify this checkout")
    endif()
    function(read_git output)
        execute_process(COMMAND "${GIT_EXECUTABLE}" --no-optional-locks -C "${SOURCE_DIR}" ${ARGN}
            OUTPUT_VARIABLE value OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
        set("${output}" "${value}" PARENT_SCOPE)
    endfunction()
    read_git(revision rev-parse --verify HEAD)
    read_git(description describe --always --dirty --abbrev=12)
    read_git(status status --porcelain --untracked-files=normal --ignore-submodules=none)
    read_git(current_revision rev-parse --verify HEAD)
    if(NOT revision STREQUAL current_revision)
        message(FATAL_ERROR "Git HEAD changed while recording build provenance")
    endif()
    if(NOT status STREQUAL "")
        set(dirty true)
    endif()
endif()

if(BUILD_TYPE STREQUAL "")
    set(BUILD_TYPE Unspecified)
endif()
foreach(value IN ITEMS description BUILD_TYPE)
    string(REPLACE "\\" "\\\\" "${value}" "${${value}}")
    string(REPLACE "\"" "\\\"" "${value}" "${${value}}")
endforeach()

# Ninja runs this script every build and rebuilds dependants only when the
# header changes.
file(CONFIGURE OUTPUT "${HEADER}" CONTENT [=[
#pragma once

#include <string_view>

namespace jgt::build {
inline constexpr std::string_view version = "@VERSION@";
inline constexpr std::string_view revision = "@revision@";
inline constexpr std::string_view description = "@description@";
inline constexpr std::string_view type = "@BUILD_TYPE@";
inline constexpr std::string_view compiler = "@COMPILER@";
inline constexpr bool dirty = @dirty@;
inline constexpr std::string_view versionLine =
    "@VERSION@ revision=@revision@ describe=@description@ dirty=@dirty@ build_type=@BUILD_TYPE@";
}
]=] @ONLY)
