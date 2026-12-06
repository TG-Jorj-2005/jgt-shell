#pragma once

#include <algorithm>
#include <string>
#include <string_view>

#include <nlohmann/json.hpp>

namespace jgt::config::detail {

inline nlohmann::json::json_pointer settingPointer(std::string_view id, std::string_view monitor = {}) {
    std::string path = "/" + std::string(id);
    std::ranges::replace(path, '.', '/');
    if (monitor.empty()) {
        return nlohmann::json::json_pointer(path);
    }
    return nlohmann::json::json_pointer("/monitors") / std::string(monitor) /
        nlohmann::json::json_pointer(path);
}

inline void writeSetting(nlohmann::json& target, std::string_view id, nlohmann::json value,
                         std::string_view monitor = {}) {
    const auto pointer = settingPointer(id, monitor);
    target[pointer] = std::move(value);
    auto& section = target.at(pointer.parent_pointer());
    // Canonical edits take precedence over aliases accepted by older loaders.
    if (id == "wallpaper.path") {
        section.erase("directory");
    } else if (id == "wallpaper.color") {
        section.erase("backgroundColor");
    } else if (id == "accessibility.reduceMotion") {
        section.erase("reducedMotion");
    } else if (id == "diagnostics.moduleLevels") {
        section.erase("verbosity");
    }
}

} // namespace jgt::config::detail
