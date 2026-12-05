cmake_minimum_required(VERSION 3.28)

set(source [=[
#include "builtin_themes.hpp"

namespace jgt::theme::detail {
namespace {
constexpr BuiltinDocument documents[] = {
]=])
foreach(theme IN LISTS THEMES)
    get_filename_component(id "${theme}" NAME_WLE)
    if(NOT id MATCHES "^[a-z0-9]+([.-][a-z0-9]+)*$")
        message(FATAL_ERROR "Invalid built-in theme filename: ${theme}")
    endif()
    file(READ "${theme}" json)
    set(delimiter jgt_theme)
    while(json MATCHES "\\)${delimiter}\"")
        string(APPEND delimiter "_")
        string(LENGTH "${delimiter}" delimiter_length)
        if(delimiter_length GREATER 16)
            message(FATAL_ERROR "Cannot find a C++ raw string delimiter for ${theme}")
        endif()
    endwhile()
    string(APPEND source "    {\"builtin:${id}\", R\"${delimiter}(${json})${delimiter}\"},\n")
endforeach()
string(APPEND source [=[
};
} // namespace

std::span<const BuiltinDocument> builtinDocuments() noexcept { return documents; }
} // namespace jgt::theme::detail
]=])
file(WRITE "${OUTPUT}" "${source}")
